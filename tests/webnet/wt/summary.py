#!/usr/bin/env python3
"""Read what run.sh left behind and say what passed, with the numbers.

    python3 summary.py <results directory> [group ...]

Exits 0 when every check of the named groups passed.
"""
import json
import os
import re
import sys

results = sys.argv[1]
groups = sys.argv[2:] or ['self', 'ab', 'cd', 'e', 'f']
failed = 0


def check(label, ok, detail=''):
    global failed
    failed += 0 if ok else 1
    print('%s  %-34s %s' % ('PASS' if ok else 'FAIL', label, detail))


def read(name):
    try:
        with open(os.path.join(results, name), errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def evaluations(name):
    """What each eval step of a browser run returned, in order: (expression, value)."""
    out = []
    for line in read(name + '/console.txt').splitlines():
        match = re.match(r'\[eval\] (.*) => (.*)$', line)
        if match:
            try:
                out.append((match.group(1), json.loads(match.group(2))))
            except ValueError:
                out.append((match.group(1), None))
    return out


def result(name, expression, which=0):
    found = [value for text, value in evaluations(name) if text.startswith(expression)]
    return found[which] if len(found) > which and isinstance(found[which], (dict, str)) else {}


def host_log(name):
    """The host's log lines as (seconds since it started, text), and when it started (Unix ms)."""
    lines, started = [], 0
    for line in read(name + '-host.txt').splitlines():
        match = re.match(r'\[\s*([0-9.]+)\] (.*)$', line)
        if match:
            lines.append((float(match.group(1)), match.group(2)))
            begun = re.search(r'started at (\d+)', match.group(2))
            if begun:
                started = int(begun.group(1))
    return lines, started


def browser_errors(name):
    return [line for line in read(name + '/console.txt').splitlines()
            if ('[exception]' in line or '[driver]' in line or 'TIMED OUT' in line)]


def check_echo(label, r, least_percent):
    sent, intact = r.get('sent', 0), r.get('intact', 0)
    ok = sent > 0 and intact >= sent * least_percent / 100 and r.get('unknown', 1) == 0 and r.get('closed') is False
    check(label, ok, '%s of %s back intact (%s%% lost), %s damaged or foreign, %s/s, round trip %s ms average, %s ms worst'
          % (intact, sent, r.get('lostPercent'), r.get('unknown'), r.get('perSecond'), r.get('rttAvgMs'), r.get('rttMaxMs')))


def check_burst(label, r):
    after = r.get('afterwards', {})
    ok = r.get('arrivedPercent', 0) >= 90 and r.get('damaged', 1) == 0 and after.get('intact', 0) >= 45 and after.get('closed') is False
    check(label, ok, '%s of %s arrived (%s%%) within %s ms, %s damaged; afterwards %s of %s echoes'
          % (r.get('intact'), r.get('asked'), r.get('arrivedPercent'), r.get('spreadMs'), r.get('damaged'),
             after.get('intact'), after.get('sent')))


if read('test-certs.txt').strip() == '1':
    print('NOTE  the browser tests ran with a throwaway certificate, not the built-in ones (see run.sh)')

if 'self' in groups:
    for name in ('selftest.txt', 'selftest-asan.txt'):
        text = read(name)
        check('self-test (%s)' % ('sanitizers' if 'asan' in name else 'plain'), 'all passed' in text and 'status 0' in text,
              ' '.join(text.split('\n')[:1]))

if 'ab' in groups:
    r = result('ab', 'connect()')
    check('A connect', 0 < r.get('connectMs', 0) < 3000, '%s ms; maxDatagramSize %s' % (r.get('connectMs'), r.get('maxDatagramSize')))
    check_echo('A echo 1000 x 1-1100 bytes', result('ab', 'echoTest(1000'), 99)
    check_burst('B burst 400 x 1000 bytes', result('ab', 'burstTest('))
    r = result('ab', 'sizeTest()')
    check('largest datagram', r.get('pageToHost', 0) >= 1100 and r.get('hostToPage', 0) >= 1100,
          'page to host %s bytes (browser says %s), host to page %s bytes (host accepts %s)'
          % (r.get('pageToHost'), r.get('maxDatagramSize'), r.get('hostToPage'), r.get('hostAccepts')))
    check_echo('A echo again, after the burst', result('ab', 'echoTest(1000', 1), 99)
    check('A, B browser errors', not browser_errors('ab'), '; '.join(browser_errors('ab'))[:200])

if 'cd' in groups:
    log, started = host_log('cd')

    r = result('c', 'idleTest(')
    check('C idle 90 s', r.get('sent', 0) >= 15 and r.get('echoed') == r.get('sent') and r.get('closed') is False,
          '%s of %s echoes over %s s, closed: %s %s' % (r.get('echoed'), r.get('sent'), r.get('seconds'), r.get('closed'),
                                                       r.get('closedReason') or ''))

    for name, least in (('d-stays', 99), ('d-closes', 99), ('d-killed', 99)):
        r = result(name, 'taggedTest(')
        ok = r.get('sent', 0) > 0 and r.get('foreign', 1) == 0 and r.get('own', 0) >= r.get('sent', 0) * least / 100
        if name == 'd-stays':
            ok = ok and r.get('closed') is False
        check('D own echoes only (%s)' % name[2:], ok,
              '%s sent, %s own echoes, %s of another page, over %s s' % (r.get('sent'), r.get('own'), r.get('foreign'), r.get('seconds')))

    connected = [t for t, text in log if 'a browser connected from' in text]
    check('D four browsers connected', len(connected) == 4, '%d connections in the host log' % len(connected))

    # The page that closed: the host must say so at once.
    said = result('d-closes', 'closeNow()')
    closed_at = int(re.sub(r'\D', '', said)) if isinstance(said, str) and re.search(r'\d', said) else 0
    gone = [t for t, text in log if 'is gone (the page closed its session' in text or 'is gone (closed by the browser' in text]
    delay = (started + gone[0] * 1000 - closed_at) / 1000 if gone and closed_at and started else None
    check('D close is logged', delay is not None and -0.5 <= delay <= 3, 'logged %s s after the page closed' % (
        'never' if delay is None else round(delay, 2)))

    # The page whose browser was killed: the host must notice within the idle timeout.
    said = result('d-killed', '"killed at')
    killed_at = int(re.sub(r'\D', '', said)) if isinstance(said, str) and re.search(r'\d', said) else 0
    silent = [t for t, text in log if 'is gone (it stopped answering' in text]
    delay = (started + silent[0] * 1000 - killed_at) / 1000 if silent and killed_at and started else None
    check('D silence is logged', delay is not None and 20 <= delay <= 45, 'logged %s s after the browser was killed' % (
        'never' if delay is None else round(delay, 1)))

    for name in ('c', 'd-stays', 'd-closes', 'd-killed'):
        errors = browser_errors(name)
        if errors:
            check('browser errors (%s)' % name, False, '; '.join(errors)[:200])

if 'e' in groups:
    log, started = host_log('e')
    first, second = result('e', 'echoTest(', 0), result('e', 'echoTest(', 1)
    check_echo('E echo before reload', first, 99)
    check_echo('E echo after reload', second, 99)
    ports = [re.search(r':(\d+)\.$', text).group(1) for t, text in log if 'a browser connected from' in text]
    gone = [text for t, text in log if 'is gone' in text]
    check('E reconnects from a new port', len(ports) == 2 and ports[0] != ports[1], 'ports %s' % ', '.join(ports))
    check('E old connection closed', len(gone) >= 1 and 'the host shut down' not in gone[0], gone[0] if gone else 'not logged')
    check('E browser errors', not browser_errors('e'), '; '.join(browser_errors('e'))[:200])

if 'f' in groups:
    for name, label in (('f-plain-fuzz.txt', 'F fuzz, ordinary build'), ('f-fuzz.txt', 'F fuzz, sanitizers')):
        text = read(name)
        runs = len(re.findall(r'^status \d+', text, re.M))
        sent = sum(int(n) for n in re.findall(r'total: (\d+) datagrams', text))
        memory = re.search(r'VmRSS:\s*(\d+) kB', text)
        ok = runs > 0 and runs == len(re.findall(r'^status 0$', text, re.M)) and 'host status 0' in text and 'NOT ANSWERING' not in text
        check(label, ok, '%d datagrams in %d runs, host alive after each, exit status %s, %s MB resident at the end'
              % (sent, runs, (re.search(r'host status (\d+)', text) or [0, '?'])[1], round(int(memory.group(1)) / 1024) if memory else '?'))

    log_text = read('f-host.txt')
    trouble = [line for line in log_text.splitlines() if 'Sanitizer' in line or 'runtime error' in line or 'Assertion' in line]
    check('F sanitizers silent', bool(log_text) and not trouble, trouble[0][:160] if trouble else '%d log lines' % len(log_text.splitlines()))

    r = result('f', 'connect()')
    check('F browser still connects', 0 < r.get('connectMs', 0) < 3000, '%s ms' % r.get('connectMs'))
    check_echo('F echo, sanitizer build', result('f', 'echoTest(1000'), 99)
    check_burst('F burst, sanitizer build', result('f', 'burstTest('))

print()
print('%d check%s failed' % (failed, '' if failed == 1 else 's') if failed else 'all checks passed')
sys.exit(1 if failed else 0)
