"""Splitting a working tree into commits: hunks cut at every unchanged line, staged straight into the index,
compiled from an export of the index, and committed one plan step at a time. harness.py calls these.

Hunks come from `git diff -U0`, so two fixes on neighbouring lines are separate hunks, unlike the default three
lines of context, which merges them. A hunk is applied to the index copy of its file, never to the working tree.
"""
import difflib
import filecmp
import io
import json
import os
import re
import shlex
import shutil
import subprocess
import tarfile
from concurrent.futures import ThreadPoolExecutor

import lint

HUNK_HEAD = re.compile(r'^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@ ?(.*)$')
NO_NEWLINE = '\\ No newline at end of file'
ENCODING = dict(encoding='utf-8', errors='surrogateescape')  # keeps any byte as it is
MESSAGE_WIDTH = 72


def git(repo, *args, data=None, check=True):
    r = subprocess.run(['git', '-C', repo] + list(args), input=data, capture_output=True, check=False)
    if check and r.returncode:
        raise RuntimeError('git %s: %s' % (' '.join(args), r.stderr.decode(errors='replace').strip()))
    return r.stdout


def parse_hunks(diff):
    """Hunks of a -U0 diff of one file: dicts with the old start line, old and new lines (with their line
    ends, so a missing newline at the end of the file survives), and the function name git put in the head"""
    hunks, side = [], None
    for line in diff.split('\n'):
        m = HUNK_HEAD.match(line)
        if m:
            old_len = 1 if m.group(2) is None else int(m.group(2))
            hunks.append(dict(old_start=int(m.group(1)), old_len=old_len, old=[], new=[], func=m.group(5)))
            side = None
        elif not hunks:
            continue
        elif line == NO_NEWLINE and side:
            side[-1] = side[-1][:-1]
        elif line.startswith('-'):
            side = hunks[-1]['old']
            side.append(line[1:] + '\n')
        elif line.startswith('+'):
            side = hunks[-1]['new']
            side.append(line[1:] + '\n')
    return hunks


def file_hunks(repo, path):
    diff = git(repo, 'diff', '-U0', '--no-color', '--no-ext-diff', '--', path).decode(**ENCODING)
    return parse_hunks(diff)


def describe(hunk):
    first = (hunk['new'] or hunk['old'] or [''])[0].strip()
    return '-%d,%d +%d  %s | %s' % (hunk['old_start'], hunk['old_len'], len(hunk['new']), hunk['func'][:50],
                                   first[:60])


def select(hunks, numbers=(), func=None, text=None, not_text=None):
    """The hunks with the given 1-based numbers, or all; then those whose function head matches func, whose
    changed lines match text, and whose changed lines don't match not_text (regular expressions)"""
    chosen = [h for i, h in enumerate(hunks, 1) if not numbers or i in numbers]
    if func:
        chosen = [h for h in chosen if re.search(func, h['func'])]
    if text:
        chosen = [h for h in chosen if re.search(text, ''.join(h['old'] + h['new']))]
    if not_text:
        chosen = [h for h in chosen if not re.search(not_text, ''.join(h['old'] + h['new']))]
    return chosen


def split_lines(content):
    """Lines with their ends, split at newlines only (str.splitlines also splits at form feeds and others)"""
    lines = [l + '\n' for l in content.split('\n')]
    lines[-1] = lines[-1][:-1]
    return lines if lines[-1] else lines[:-1]


def apply_hunks(content, hunks):
    """content with the hunks applied; each hunk's old lines must be where it says"""
    lines = split_lines(content)
    for h in sorted(hunks, key=lambda h: h['old_start'], reverse=True):
        # A pure insertion's start is the line it comes after, any other hunk's start is its first line
        at = h['old_start'] if h['old_len'] == 0 else h['old_start'] - 1
        if lines[at:at + h['old_len']] != h['old']:
            raise ValueError('hunk at line %d does not match the index' % h['old_start'])
        lines[at:at + h['old_len']] = h['new']
    return ''.join(lines)


def read_text(path):
    with open(path, **ENCODING) as f:
        return f.read()


def index_blob(repo, path):
    return git(repo, 'show', ':' + path).decode(**ENCODING)


def write_index(repo, path, content):
    entry = git(repo, 'ls-files', '-s', '--', path).decode().split()
    # A file new in this commit has no index entry yet, so it takes the mode of the working tree file
    executable = os.access(os.path.join(repo, path), os.X_OK)
    mode = entry[0] if entry else '100755' if executable else '100644'
    sha = git(repo, 'hash-object', '-w', '--stdin', data=content.encode(**ENCODING)).decode().strip()
    git(repo, 'update-index', '--add', '--cacheinfo', '%s,%s,%s' % (mode, sha, path))


def stage(repo, path, numbers=(), func=None, text=None, not_text=None, count=None, source=None, delete=False):
    """Stages chosen -U0 hunks of path, all of a new file, the content of source as the index version of path
    (for a commit that needs part of a hunk), or the removal of path. Returns (staged, total) hunk counts."""
    if delete:
        git(repo, 'rm', '--cached', '-q', '--', path)
        return 1, 1
    if source is not None:
        write_index(repo, path, read_text(source))
        return 1, 1
    if not git(repo, 'ls-files', '--', path).strip():
        git(repo, 'add', '--', path)  # a new file goes in whole
        return 1, 1
    if git(repo, 'diff', '--numstat', '--', path).startswith(b'-\t-\t'):
        if numbers or func or text or not_text:
            raise ValueError('%s: not a text, so it has no hunks to choose' % path)
        git(repo, 'add', '--', path)  # a picture, say
        return 1, 1
    hunks = file_hunks(repo, path)
    chosen = select(hunks, numbers, func, text, not_text)
    if count is not None and len(chosen) != count:
        raise ValueError('%s: %d hunks match, %d expected' % (path, len(chosen), count))
    if not chosen:
        raise ValueError('%s: no hunk matches' % path)
    write_index(repo, path, apply_hunks(index_blob(repo, path), chosen))
    return len(chosen), len(hunks)


def whitespace_errors(repo):
    """Trailing whitespace and the like on staged added lines, as git reports them"""
    return git(repo, 'diff', '--cached', '--check', check=False).decode(errors='replace').strip()


def format_errors(repo):
    """The files whose staged lines clang-format would change, when the repository has a .clang-format"""
    if not os.path.exists(os.path.join(repo, '.clang-format')):
        return []
    return lint.format_changed(repo, 'HEAD', staged=True, check=True)


def compile_commands(build):
    path = os.path.join(build, 'compile_commands.json')
    if os.path.exists(path):
        with open(path) as f:
            return json.load(f)
    out = subprocess.run(['ninja', '-C', build, '-t', 'compdb'], capture_output=True, text=True, check=True)
    return json.loads(out.stdout)


def syntax_only(args, repo, export):
    """A compile command turned into a syntax check of the exported copy"""
    out, skip = [], False
    for a in args:
        if skip:
            skip = False
        elif a in ('-o', '-MF', '-MT', '-MQ'):
            skip = True
        elif a not in ('-c', '-MD', '-MMD'):
            out.append(a.replace(repo + '/', export + '/'))
    return out + ['-fsyntax-only']


INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]([^">]+)[">]', re.M)


def including_sources(export, sources, headers):
    """The sources (repo-relative, read from the export) that include one of the headers, directly or through
    other headers of the export, matched by file name: a staged header alone has nothing to compile"""
    cache = {}

    def includes(rel):
        if rel not in cache:
            try:
                with open(os.path.join(export, rel), errors='replace') as f:
                    cache[rel] = set(os.path.basename(i) for i in INCLUDE.findall(f.read()))
            except OSError:
                cache[rel] = set()
        return cache[rel]

    names = set(os.path.basename(h) for h in headers)
    others = [os.path.relpath(os.path.join(d, f), export) for d, _, files in os.walk(export)
              for f in files if f.endswith('.h')]
    grew = True
    while grew:
        grew = False
        for h in others:
            if os.path.basename(h) not in names and includes(h) & names:
                names.add(os.path.basename(h))
                grew = True
    return [s for s in sources if includes(s) & names]


def compile_staged(repo, export, builds, sources):
    """Exports the index and compiles each source from it with each build's flags; a header stands for the
    sources of each build that include it. Returns a list of (build, source, ok, first errors)."""
    repo = os.path.realpath(repo)
    export = os.path.abspath(export).rstrip('/')
    shutil.rmtree(export, ignore_errors=True)
    git(repo, 'checkout-index', '-a', '-f', '--prefix=' + export + '/')
    headers = [s for s in sources if s.endswith('.h')]
    jobs = []
    for build in builds:
        by_file = {os.path.realpath(os.path.join(e['directory'], e['file'])): e for e in compile_commands(build)}
        files = [s for s in sources if not s.endswith('.h')]
        if headers:
            known = [os.path.relpath(f, repo) for f in sorted(by_file) if f.startswith(repo + '/')]
            files += [s for s in including_sources(export, known, headers) if s not in files]
        for src in files:
            e = by_file.get(os.path.join(repo, src))
            if not e:
                continue
            args = e['arguments'] if 'arguments' in e else shlex.split(e['command'])
            jobs.append((os.path.basename(build), src, syntax_only(args, repo, export), e['directory']))

    def compiled(job):
        build, src, args, folder = job
        r = subprocess.run(args, cwd=folder, capture_output=True, text=True, errors='replace')
        return build, src, r.returncode == 0, [l for l in r.stderr.splitlines() if 'error' in l][:5]

    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        return list(pool.map(compiled, jobs))


def not_compiled(sources, results, builds):
    """A line for each source that none of the builds compiled. A header has nothing to compile by itself"""
    compiled = {src for _, src, _, _ in results}
    names = ','.join(os.path.basename(build) for build in builds)
    return ['%s is in none of the builds %s (UEFIExtract sources: --builds plain,root)' % (src, names)
            for src in sources if not src.endswith('.h') and src not in compiled]


def export_tree(repo, source, dest):
    """Makes dest hold the files of a git ref, or of the index when source is 'index'. Only files whose
    content differs are rewritten, and files gone from source are removed, so a build in dest is incremental."""
    tmp = dest.rstrip('/') + '.new'
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    if source == 'index':
        git(repo, 'checkout-index', '-a', '-f', '--prefix=' + tmp + '/')
    else:
        with tarfile.open(fileobj=io.BytesIO(git(repo, 'archive', '--format=tar', source))) as tar:
            # Not every Python 3.10 has the filters
            tar.extractall(tmp, **({'filter': 'data'} if hasattr(tarfile, 'data_filter') else {}))
    wanted = set()
    for root, _, files in os.walk(tmp):
        for f in files:
            rel = os.path.relpath(os.path.join(root, f), tmp)
            wanted.add(rel)
            new, old = os.path.join(tmp, rel), os.path.join(dest, rel)
            if not (os.path.exists(old) and filecmp.cmp(new, old, shallow=False)):
                os.makedirs(os.path.dirname(old), exist_ok=True)
                shutil.copyfile(new, old)
                shutil.copymode(new, old)
    for root, _, files in os.walk(dest):
        for f in files:
            if os.path.relpath(os.path.join(root, f), dest) not in wanted:
                os.remove(os.path.join(root, f))
    shutil.rmtree(tmp)


def staged_sources(repo):
    """The staged sources a commit holds, without the ones it removes"""
    names = git(repo, 'diff', '--cached', '--name-only', '--diff-filter=d').decode().split('\n')
    return [n for n in names if n.endswith(('.cpp', '.c', '.h'))]


def staged_removals(repo):
    """The staged sources a commit removes"""
    names = git(repo, 'diff', '--cached', '--name-only', '--diff-filter=D').decode().split('\n')
    return [n for n in names if n.endswith(('.cpp', '.c', '.h'))]


def commit_command(message):
    """UEFITOOL_COMMIT_CMD names a local command that makes the commit from a message file (it gets the
    file as its last argument); git commit -F otherwise"""
    cmd = os.environ.get('UEFITOOL_COMMIT_CMD')
    return (shlex.split(cmd) if cmd else ['git', 'commit', '-q', '-F']) + [message]


def message_faults(text):
    """What keeps a commit message from being used: lines too wide, no title, or no empty line below it"""
    lines = text.rstrip('\n').split('\n')
    faults = ['line %d has %d characters' % (n, len(l)) for n, l in enumerate(lines, 1) if len(l) > MESSAGE_WIDTH]
    if not lines[0].strip():
        faults.append('no title')
    if len(lines) > 1 and lines[1].strip():
        faults.append('no empty line below the title')
    return faults


def load_plan(path):
    """A plan is JSON: {"commits": [{"message": FILE, "stage": [STEP...], "compile": [SOURCE...]}]}, where a
    step is {"file": PATH} with optional "numbers", "func", "text", "not_text", "count", "from" (a file whose
    content becomes the index version) or "delete": true (stages the file's removal). "file" and "compile"
    paths are relative to the repository, "message" and "from" paths to the plan."""
    with open(path) as f:
        plan = json.load(f)
    base = os.path.dirname(os.path.abspath(path))
    for c in plan['commits']:
        c['message'] = os.path.join(base, c['message'])
        for s in c['stage']:
            if 'from' in s:
                s['from'] = os.path.join(base, s['from'])
    return plan['commits']


def check_plan(commits):
    """Refuses a plan that stages a file whole in one commit and stages it again in a later one: the whole file
    would carry the later commit's change into the earlier commit, and compiling each commit can't notice."""
    selectors = ('numbers', 'func', 'text', 'not_text', 'from')
    whole = {}
    for number, c in enumerate(commits, 1):
        for s in c['stage']:
            if s['file'] in whole:
                raise ValueError('%s is staged whole in commit %d and again in commit %d; give commit %d a "from" '
                                 'version' % (s['file'], whole[s['file']], number, whole[s['file']]))
        for s in c['stage']:
            if not any(k in s for k in selectors):
                whole[s['file']] = number


def check_files(repo, commits):
    """Refuses a plan whose steps name files that aren't there, or whose messages can't be used, before anything is
    staged. A file to delete
    must be in the index; a step with "from" may name a file the working tree doesn't hold yet."""
    missing = []
    for number, c in enumerate(commits, 1):
        if not os.path.exists(c['message']):
            missing.append('%s (commit %d)' % (c['message'], number))
        for s in c['stage']:
            if s.get('delete'):
                if not git(repo, 'ls-files', '--', s['file']).strip():
                    missing.append('%s (commit %d, not in the index)' % (s['file'], number))
            elif 'from' in s and not os.path.exists(s['from']):
                missing.append('%s (commit %d)' % (s['from'], number))
            elif 'from' not in s and not os.path.exists(os.path.join(repo, s['file'])):
                removed = git(repo, 'ls-files', '--', s['file']).strip()
                hint = ', removed: stage that with "delete": true' if removed else ''
                missing.append('%s (commit %d%s)' % (s['file'], number, hint))
    if missing:
        raise ValueError('the plan names files that are not there: ' + ', '.join(missing))
    for c in commits:
        faults = message_faults(read_text(c['message']))
        if faults:
            raise ValueError('%s: %s' % (c['message'], ', '.join(faults)))


def check_writable(path):
    """Fails before anything is staged when the export folder can't be written, as in an agent's sandbox that
    keeps the builds folder read-only"""
    try:
        os.makedirs(path, exist_ok=True)
        probe = os.path.join(path, '.write-test')
        with open(probe, 'w'):
            pass
        os.remove(probe)
    except OSError as e:
        raise RuntimeError('cannot write the export folder %s (%s); run where it can be written' % (path, e))


def stale_lines(repo, path, source):
    """Lines a "from" version adds to the index version that the working tree file doesn't hold. A version
    written before an earlier commit changed the file brings that commit's old lines back; a line a later
    commit of the plan changes again shows here too, so this only warns."""
    try:
        base = index_blob(repo, path).split('\n')
    except RuntimeError:
        base = []
    new = read_text(source).split('\n')
    final_path = os.path.join(repo, path)
    final = set(read_text(final_path).split('\n')) if os.path.exists(final_path) else set()
    added = []
    for op, _, _, j1, j2 in difflib.SequenceMatcher(None, base, new, autojunk=False).get_opcodes():
        if op in ('replace', 'insert'):
            added += [line for line in new[j1:j2] if line not in final]
    return added


def run_plan(repo, commits, builds, export, first=1, dry_run=False, simulate=False, log=print, last=None):
    """Stages, compiles and commits each commit of the plan in turn, from the first-th to the last-th. Stops at
    the first problem; with dry_run, stops after staging and compiling one commit and leaves it staged. With
    simulate, stages and compiles every commit on top of the one before without committing, then resets the
    index."""
    check_plan(commits)
    check_files(repo, commits)
    check_writable(export)
    try:
        _run_plan(repo, commits, builds, export, first, dry_run, simulate, log, last)
    finally:
        if simulate:
            git(repo, 'reset', '-q')
            log('index reset to HEAD')


def _run_plan(repo, commits, builds, export, first, dry_run, simulate, log, last):
    for number, c in enumerate(commits, 1):
        if number < first:
            continue
        if last is not None and number > last:
            break
        log('== %d %s' % (number, read_text(c['message']).split('\n', 1)[0]))
        if not (simulate and number > first) and git(repo, 'diff', '--cached', '--name-only').strip():
            raise RuntimeError('the index already has staged changes: run git reset -q, and stage a file that '
                               'git rm or git mv removed with "delete": true')
        before = git(repo, 'write-tree').decode().strip()
        for s in c['stage']:
            if 'from' in s:
                stale = stale_lines(repo, s['file'], s['from'])
                if stale:
                    log('  warning: the "from" version of %s adds %d lines the working tree lacks, first: %s'
                        % (s['file'], len(stale), stale[0].strip()[:60]))
            staged, total = stage(repo, s['file'], s.get('numbers', ()), s.get('func'), s.get('text'),
                                  s.get('not_text'), s.get('count'), s.get('from'), s.get('delete', False))
            log('  %s %d of %d hunks of %s' % ('removed' if s.get('delete') else 'staged', staged, total,
                                               s['file']))
        # The commit's own diffstat, to check the message against what the commit holds
        after = git(repo, 'write-tree').decode().strip()
        for line in git(repo, 'diff', '--stat=110', before, after).decode().rstrip().split('\n'):
            log('  | ' + line.strip())
        problems = whitespace_errors(repo)
        if problems:
            raise RuntimeError('whitespace errors in staged lines:\n' + problems)
        unformatted = format_errors(repo)
        if unformatted:
            raise RuntimeError('staged lines clang-format would change, in %s; run harness.py format before '
                               'staging' % ', '.join(unformatted))
        sources = c.get('compile', staged_sources(repo))
        results = compile_staged(repo, export, builds, sources)
        for build, src, ok, errors in results:
            log('  %-6s %s: %s' % (build, src, 'ok' if ok else 'FAILED'))
            if not ok:
                raise RuntimeError('\n'.join(errors))
        untried = not_compiled(sources, results, builds)
        if untried:
            raise RuntimeError('\n'.join(untried))
        if dry_run:
            log('  dry run: left staged, not committed')
            return
        if simulate:
            continue
        r = subprocess.run(commit_command(c['message']), cwd=repo, capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError('commit failed: ' + (r.stderr or r.stdout).strip())
        log('  ' + git(repo, 'log', '-1', '--format=%h %s').decode().strip())
    if simulate:
        left = git(repo, 'diff', '--name-only').decode().strip()
        log('left unstaged after all commits: ' + (left.replace('\n', ', ') if left else 'nothing'))
        return
    left = git(repo, 'status', '--porcelain', '--untracked-files=no').decode().strip()
    log('left in the working tree: ' + (left.replace('\n', ', ') if left else 'nothing'))
