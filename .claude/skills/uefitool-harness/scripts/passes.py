"""What passed before, so that nobody waits for it twice. A step that runs over the corpus notes the sources of its
builds and the images and baselines it read. The same step on the same ones can only end the same way again, so it
is left out: after a commit that only changes documents, and for a landing right behind a check by hand.

The skill's own scripts don't count, because selftest tests them, and a change to them says nothing new about the
parser. After a fix to a script that overlooked failures, or with a new compiler or Qt, --again runs a step anyway.
"""
import hashlib
import json
import os
import time

FILE = 'passed.json'
# The states remembered of each step, so that going back to another branch finds its own again
KEPT = 8


def folder_state(folders):
    """A hash over the names, sizes and times of the files in folders. Recording a baseline changes its time"""
    total = hashlib.sha256()
    for folder in folders:
        for root, dirs, files in os.walk(folder):
            dirs.sort()
            for name in sorted(files):
                path = os.path.join(root, name)
                st = os.stat(path)
                line = '%s %d %d\n' % (path, st.st_size, st.st_mtime_ns)
                total.update(line.encode('utf-8', 'surrogateescape'))
    return total.hexdigest()


def key(*parts):
    """One hash over everything a step depends on"""
    return hashlib.sha256(json.dumps(parts).encode()).hexdigest()


def load(builds):
    try:
        with open(os.path.join(builds, FILE)) as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def when(builds, step, state):
    """When the step passed in this state, or None"""
    return next((p['when'] for p in load(builds).get(step, []) if p['state'] == state), None)


def note(builds, step, state):
    """Notes that the step passed in this state just now"""
    passed = load(builds)
    others = [p for p in passed.get(step, []) if p['state'] != state]
    passed[step] = [{'state': state, 'when': time.strftime('%Y-%m-%d %H:%M')}] + others[:KEPT - 1]
    path = os.path.join(builds, FILE)
    with open(path + '.new', 'w') as f:
        json.dump(passed, f, indent=1)
    os.replace(path + '.new', path)
