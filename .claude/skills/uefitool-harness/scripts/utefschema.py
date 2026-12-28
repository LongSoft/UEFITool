"""Holds lines of UTEF, the exchange format in common/utef, against its schema. It knows the keywords that the
schema uses, and stops at any other one, so that no rule is skipped unseen."""
import json
import os
import re

SCHEMA = os.path.join('common', 'utef', 'utef.schema.json')
KINDS = {'object': dict, 'array': list, 'string': str, 'integer': int, 'boolean': bool}
SILENT = {'$schema', 'title', 'description', '$defs', 'then', 'else'}


def load(repo):
    with open(os.path.join(repo, SCHEMA), encoding='utf-8') as f:
        return json.load(f)


def is_kind(value, kind):
    # Python takes True for a number
    return isinstance(value, KINDS[kind]) and (kind == 'boolean' or not isinstance(value, bool))


def object_faults(value, rules, root, place):
    """What is wrong about the fields of an object"""
    out = ['%s lacks %s' % (place, name) for name in rules.get('required', []) if name not in value]
    patterns = rules.get('patternProperties', {})
    for name, inner in value.items():
        own = [part for pattern, part in patterns.items() if re.search(pattern, name)]
        if name in rules.get('properties', {}):
            own.append(rules['properties'][name])
        for part in own:
            out += faults(inner, part, root, place + '.' + name)
        if not own and rules.get('additionalProperties', True) is not True:
            out += ['%s has a field %s' % (place, name)]
    if len(value) < rules.get('minProperties', 0):
        out.append('%s has too few fields' % place)
    return out


def faults(value, rules, root, place='line'):
    """What is wrong about a value, in a list of texts"""
    if isinstance(rules, bool):
        return [] if rules else ['%s must not be there' % place]
    known = SILENT | {'$ref', 'type', 'properties', 'required', 'patternProperties', 'additionalProperties',
                      'minProperties', 'enum', 'const', 'pattern', 'minLength', 'maxLength', 'minimum', 'maximum',
                      'items', 'minItems', 'maxItems', 'allOf', 'anyOf', 'oneOf', 'if'}
    if set(rules) - known:
        raise ValueError('unknown keywords in the schema: %s' % ', '.join(sorted(set(rules) - known)))
    out = []
    if '$ref' in rules:
        out += faults(value, root['$defs'][rules['$ref'].split('/')[-1]], root, place)
    if 'type' in rules and not is_kind(value, rules['type']):
        return out + ['%s is no %s' % (place, rules['type'])]
    if 'enum' in rules and value not in rules['enum'] or 'const' in rules and value != rules['const']:
        out.append('%s is %r' % (place, value))
    if isinstance(value, dict):
        out += object_faults(value, rules, root, place)
    if isinstance(value, str):
        # Python's $ also fits in front of a line feed at the end
        pattern = re.sub(r'\$$', r'\\Z', rules.get('pattern', ''))
        if len(value) < rules.get('minLength', 0) or not re.search(pattern, value):
            out.append('%s is %r' % (place, value))
        elif len(value) > rules.get('maxLength', len(value)):
            out.append('%s has %d characters' % (place, len(value)))
    if is_kind(value, 'integer') and not rules.get('minimum', value) <= value <= rules.get('maximum', value):
        out.append('%s is %d' % (place, value))
    if isinstance(value, list):
        if len(value) < rules.get('minItems', 0):
            out.append('%s has too few items' % place)
        if len(value) > rules.get('maxItems', len(value)):
            out.append('%s has too many items' % place)
        for number, item in enumerate(value):
            out += faults(item, rules.get('items', True), root, '%s[%d]' % (place, number))
    for part in rules.get('allOf', []):
        out += faults(value, part, root, place)
    for keyword, wanted in (('anyOf', range(1, 1000)), ('oneOf', (1,))):
        if keyword in rules and sum(not faults(value, part, root, place) for part in rules[keyword]) not in wanted:
            out.append('%s fits none of its forms, or several' % place)
    if 'if' in rules:
        branch = 'else' if faults(value, rules['if'], root, place) else 'then'
        out += faults(value, rules.get(branch, True), root, place)
    return out


def lines_of(text):
    """The lines of a stream. Only a line feed ends one: str.splitlines also splits at characters that JSON allows
    inside of a text"""
    return text.removesuffix('\n').split('\n')


def stream_faults(text, schema, limit=3):
    """The first faults of the lines of a stream, with their numbers. One rule is about two lines, so the schema
    can't say it: the field "line" counts in the list that the line "start" names"""
    out, has_list = [], False
    for number, line in enumerate(lines_of(text), 1):
        read = json.loads(line)
        has_list = has_list or (number == 1 and 'list' in read)
        found = faults(read, schema, schema)
        if 'line' in read and not has_list:
            found.append('has a line of a list that "start" doesn\'t name')
        out += ['line %d: %s' % (number, fault) for fault in found]
        if len(out) >= limit:
            break
    return out[:limit]
