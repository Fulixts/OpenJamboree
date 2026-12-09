# OpenJamboree - "report this problem as a GitHub issue" (bug 62).
# Builds a prefilled https://github.com/Fulixts/OpenJamboree/issues/new link from a log (the game's .log or
# games/setup.log): the version/OS/CPU/GPU header, the error line and the last log lines, with the player's home
# folder, user name, online nickname and anything shaped like a key removed. Nothing is sent from here and there is
# no token: the player's own browser opens the form and posting needs their click on Submit.
#
#   python launcher/report_issue.py --log <file.log> [--title <error>] [--open]   (--open: browser + the log's folder)
#   python launcher/report_issue.py --selftest
# The runtime's fatal() runs it with --open after the player says Yes; prepare.py imports it on a failed setup.
import argparse, getpass, glob, os, re, subprocess, sys, urllib.parse, webbrowser

NEW_ISSUE = 'https://github.com/Fulixts/OpenJamboree/issues/new'
MAX_URL = 7000      # GitHub refuses much longer links (about 8 KB)
TAIL = 60           # log lines before the error
HEADER = re.compile(r'^(\[[ \d.]+\] )?(SwitchRecomp - |build: |system: |OpenGL: |code: |OpenJamboree setup |disk: )')
NOISE = re.compile(r'^(\[[ \d.]+\] )?(hle: |module )')   # boot listings that say nothing about an error


def nickname(log_dir):
    """the online nickname from the game's .ini next to the log; the default 'Player' says nothing about anyone"""
    for ini in glob.glob(os.path.join(log_dir, '*.ini')):
        try:
            for line in open(ini, encoding='utf-8', errors='replace'):
                k, _, v = line.partition('=')
                if k.strip() == 'nickname' and v.strip() not in ('', 'Player'): return v.strip()
        except OSError: pass
    return ''


def scrub(text, user=None, nick=''):
    """the player's home folder and user name out of every path, the nickname out, key-shaped hex out"""
    if user is None:
        try: user = getpass.getuser()
        except Exception: user = ''
    text = re.sub(r'([A-Za-z]:[\\/]+)(Users|Documents and Settings)([\\/]+)[^\\/"\'<>|:\r\n]+', r'\1\2\3<user>', text, flags=re.I)
    text = re.sub(r'/(home|Users)/[^/\s"\'<>]+', r'/\1/<user>', text)
    text = re.sub(r'/root(?=/|\b)', '/<user>', text)
    # whole words only: a nickname 'Mario' must not turn SuperMarioPartyJamboree into Super<nickname>...
    if user and len(user) >= 3: text = re.sub(r'(?<!\w)%s(?!\w)' % re.escape(user), '<user>', text, flags=re.I)
    if nick: text = re.sub(r'(?<!\w)%s(?!\w)' % re.escape(nick), '<nickname>', text, flags=re.I)
    return re.sub(r'\b[0-9a-fA-F]{32,}\b', '<hex>', text)   # prod.keys values (32/64 hex digits); 16-digit hashes stay


def build_url(log_text, title, log_name, user=None, nick=''):
    """the new-issue link, at most MAX_URL characters: the oldest tail lines go first when it is too long"""
    # scrubbed whole before the 300-character cut, so a cut can't leave half a nickname or key the scrub misses
    lines = [scrub(l.rstrip(), user, nick)[:300] for l in log_text.splitlines() if l.strip()]
    header = [l for l in lines[:400] if HEADER.match(l)][:8]
    tail = [l for l in lines if not HEADER.match(l) and not NOISE.match(l)][-TAIL:]
    title = scrub(title, user, nick).strip()[:120] or 'Problem report'
    while True:
        body = ('**What were you doing when it happened?**\n\n\n'
                '**Error**\n```\n%s\n```\n**System**\n```\n%s\n```\n**Last log lines**\n```\n%s\n```\n'
                'Please also drag the full `%s` into this box (its folder opened next to this page). '
                'Your user name and nickname were removed from the lines above.\n'
                % (title, '\n'.join(header), '\n'.join(tail), log_name))
        url = NEW_ISSUE + '?' + urllib.parse.urlencode({'labels': 'bug', 'title': title, 'body': scrub(body, user, nick)},
                                                       quote_via=urllib.parse.quote)
        if len(url) <= MAX_URL or not tail: return re.sub(r'%.?$', '', url[:MAX_URL])
        tail = tail[max(1, len(tail) // 8):]


def last_error(log_text):
    """the runtime's FATAL line (fatal() logs it last), else the last line"""
    lines = [l for l in log_text.splitlines() if l.strip()]
    for l in reversed(lines):
        if 'FATAL: ' in l: return 'Error: ' + l.split('FATAL: ', 1)[1]
    return lines[-1] if lines else ''


def open_report(url, log):
    webbrowser.open(url)
    folder = os.path.dirname(os.path.abspath(log))
    try:
        if os.name == 'nt': os.startfile(folder)
        else: subprocess.Popen(['open' if sys.platform == 'darwin' else 'xdg-open', folder])
    except OSError: pass


def report(log, title=None):
    text = open(log, encoding='utf-8', errors='replace').read()
    return build_url(text, title or last_error(text), os.path.basename(log), nick=nickname(os.path.dirname(os.path.abspath(log))))


def selftest():
    log = '\n'.join(['[   0.00] SwitchRecomp - SuperMarioPartyJamboree (runtime 0.4.1)',
                     '[   0.01] system: Windows 10.0 build 26100, AMD Ryzen 5, 12 threads, 16.0 GB RAM',
                     '[   0.46] OpenGL: NVIDIA / RTX 3060 / 4.6.0']
                    + ['[ %6d.00] filler line %d %s' % (i, i, 'x' * 200) for i in range(3000)]
                    + [r'[   0.03] dump: C:\Users\Alice Smith\Desktop\game/', '[   0.04] save: /home/alice/.local/x',
                       r'[   0.05] D:\Games\alice\OpenJamboree\games', '[   0.06] lan: player MarioFan99 joined', '[   0.06] SuperMarioFan99Party stays',
                       '[   0.07] key = ' + 'ab' * 16, '[   0.08] code c84556140322105b', '[ 999.00] FATAL: The game crashed (invalid memory access). See the .log.'])
    url = build_url(log, last_error(log), 'SuperMarioPartyJamboree.log', user='alice', nick='MarioFan99')
    body = urllib.parse.unquote(url)
    assert len(url) <= MAX_URL, len(url)
    assert url.startswith(NEW_ISSUE + '?labels=bug&title=Error%3A%20The%20game%20crashed'), url[:120]
    for leak in ('Alice Smith', '\\alice', '/alice', 'MarioFan99 joined', 'ab' * 16): assert leak.lower() not in body.lower(), leak
    for kept in ('C:\\Users\\<user>\\Desktop', '/home/<user>/.local', '<nickname> joined', 'RTX 3060', 'build 26100',
                 'SuperMarioFan99Party stays', 'filler line 2999', 'c84556140322105b', 'drag the full `SuperMarioPartyJamboree.log`'):
        assert kept in body, kept
    cut = build_url('x' * 292 + ' MarioFan99 ' + 'cd' * 16, 'e', 'a.log', user='', nick='MarioFan99')
    assert 'MarioF' not in cut and 'cdcdcdcd' not in cut, 'a line cut mid-value leaked it'
    assert scrub('/root/x and /rootfs', user='') == '/<user>/x and /rootfs'
    assert build_url('', '', 'setup.log').startswith(NEW_ISSUE)
    print('report_issue selftest ok (%d characters)' % len(url))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--log')
    ap.add_argument('--title')
    ap.add_argument('--open', action='store_true', help='open the link in the browser and the log folder')
    ap.add_argument('--print', action='store_true', help='only print the link (the default; the runtime passes it in tests)')
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    if a.selftest: return selftest()
    if not a.log: ap.error('--log is needed')
    url = report(a.log, a.title)
    print('GitHub issue link (the log lines in it are scrubbed; nothing is sent until you press Submit):\n' + url, flush=True)
    if a.open: open_report(url, a.log)


if __name__ == '__main__':
    main()
