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
MAX_LINE = 300      # diagnostic lines clipped to this size cannot establish an exact operation label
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


DRIVER_ERROR = 'The game crashed inside the graphics driver'
# Recognized graphics modules only. Other DLL or executable names can be personal file names.
DRIVER_DLL = (r'(?:atio6axx|atioglxx|amdvlk(?:32|64)|nvoglv(?:32|64)|nvoglnt|'
              r'ig(?:9|11|12)icd(?:32|64)|ig(?:xelp|lhx)icd(?:32|64)|opengl32)\.dll')
# Static replay names only, not the whole GL API or the separate GPU-thread wait. The launcher
# can run without runtime sources; the checkout selftest checks this copy against both C tables.
QUEUE_OPERATIONS = frozenset("""
glActiveTexture glAttachShader glBeginQuery glBindBuffer glBindBufferBase glBindBufferRange
glBindFramebuffer glBindImageTexture glBindProgramPipeline glBindSampler glBindSamplers
glBindTexture glBindTextures glBindVertexArray glBlendColor glBlendEquationSeparatei
glBlendFuncSeparatei glBlitFramebuffer glBufferData glBufferStorage glBufferSubData
glCheckFramebufferStatus glClear glClearBufferfi glClearBufferfv glClearBufferiv glClearBufferuiv
glClearColor glClearDepth glClearStencil glClearTexImage glClipControl glColorMask glColorMaski
glCompileShader glCompressedTexSubImage2D glCompressedTexSubImage3D glCopyBufferSubData
glCopyImageSubData glCreateProgram glCreateShader glCullFace glDebugMessageCallback
glDeleteBuffers glDeleteFramebuffers glDeleteProgram glDeleteShader glDeleteTextures glDepthFunc
glDepthMask glDepthRangeIndexed glDisable glDisableVertexAttribArray glDisablei glDispatchCompute
glDrawArrays glDrawArraysInstancedBaseInstance glDrawBuffer glDrawBuffers
glDrawElementsInstancedBaseVertexBaseInstance glEnable glEnableVertexAttribArray glEnablei
glEndQuery glFinish glFlush glFramebufferTexture glFramebufferTexture2D glFramebufferTextureLayer
glFrontFace glGenProgramPipelines glGenQueries glGenerateMipmap glGetBufferSubData glGetError
glGetProgramBinary glGetProgramInfoLog glGetProgramResourceIndex glGetProgramiv
glGetQueryObjectui64v glGetShaderInfoLog glGetShaderiv glGetString glGetStringi glGetTexImage
glGetUniformBlockIndex glGetUniformLocation glGetnTexImage glLineWidth glLinkProgram glLogicOp
glMapBufferRange glMaxShaderCompilerThreadsARB glMaxShaderCompilerThreadsKHR glMemoryBarrier
glPixelStorei glPointSize glPolygonMode glPolygonOffset glPrimitiveRestartIndex glProgramBinary
glProgramParameteri glProgramUniform4fv glProvokingVertex glReadBuffer glReadPixels
glSampleCoverage glSamplerParameterf glSamplerParameterfv glSamplerParameteri glScissor
glScissorIndexed glShaderSource glShaderStorageBlockBinding glStencilFuncSeparate
glStencilMaskSeparate glStencilOpSeparate glTexImage2D glTexParameterf glTexParameteri
glTexParameteriv glTexStorage2D glTexStorage3D glTexSubImage2D glTexSubImage3D glTextureView
glUniform1f glUniform1i glUniform1iv glUniform4fv glUniform4iv glUniformBlockBinding glUnmapBuffer
glUseProgram glUseProgramStages glVertexAttrib4f glVertexAttribDivisor glVertexAttribIPointer
glVertexAttribPointer glViewport glViewportIndexedf
""".split())
# glq_stall_report's complete batch record. The optional wait is recognized, never copied.
QUEUE_BATCH = re.compile(
    r'OpenGL thread: [0-9]+\.[0-9] KB queued, in a batch for [0-9]+ ms '
    r'\(call at runtime\+[0-9a-f]{1,8}\)(?:, queued operation: (gl[A-Za-z0-9]+))?'
    r'(?:, the GPU thread waits on it for [0-9]+ ms \((?:gl[A-Za-z0-9]+|sync call)\))?')
STAMP = re.compile(r'^\[[ \d.]+\]\s*')


def graphics_crash(lines):
    """Latest session and fatal only. Rebuild a bounded summary from typed fields, never raw dump rows."""
    boot, header_end, active, result = 0, None, None, None
    for n, line in enumerate(lines):
        msg = STAMP.sub('', line).strip()
        if msg.startswith('SwitchRecomp - '):
            boot, header_end, active, result = n, None, None, None
        elif msg.startswith('*** Crash (signal '):
            if header_end is None: header_end = n
            active, result = {}, None
            m = re.match(r'^\*\*\* Crash \(signal (-?[0-9]{1,10})\)(?: |$)', msg)
            if m: active['signal'] = m[1]
        elif msg.startswith('FATAL: '):
            result = None
            if msg.startswith('FATAL: ' + DRIVER_ERROR + ' ('):
                m = re.fullmatch(r'FATAL: ' + DRIVER_ERROR + r' \((' + DRIVER_DLL + r')\)\.', msg, re.I | re.ASCII)
                dll = m[1].lower() if m else None
                fields = active or {}
                rows = []
                if 'signal' in fields: rows.append('Signal: ' + fields['signal'])
                if dll:
                    where = dll
                    if fields.get('module') == dll: where += ' +' + fields['offset']
                    rows.append('Driver: ' + where)
                if 'queue' in fields: rows.append('OpenGL queue: ' + fields['queue'])
                if fields.get('postcheck'): rows.append('OpenGL worker phase: post-call glFinish check (context only)')
                if 'checked' in fields: rows.append('Per-call check: active at crash')
                result = slice(boot, n if header_end is None else header_end), dll, rows or ['No recognized crash details.']
            active = None
        elif active is not None:
            m = re.fullmatch(r'in (' + DRIVER_DLL + r') \+([0-9a-f]{1,8}), on a (?:game thread|runtime thread \(GPU, audio or window\))', msg, re.I | re.ASCII)
            if m: active['module'], active['offset'] = m[1].lower(), m[2].lower()
            m = re.match(r'OpenGL thread: (?:[0-9.]+ KB queued, )?(off|idle|waiting for the driver lock|in a batch)\b', msg)
            if m:
                state = m[1]
                call = re.search(r'\(call at runtime\+([0-9a-f]{1,8})\)', msg, re.ASCII)
                batch = QUEUE_BATCH.fullmatch(msg) if len(line) < MAX_LINE else None
                if state == 'in a batch' and call:
                    state += ' (runtime+' + call[1] + ')'
                    if batch and batch[1] in QUEUE_OPERATIONS:
                        state += '; queued operation: ' + batch[1] + ' (context only)'
                active['queue'] = state
                active['postcheck'] = False
                # Keep the existing queue line unchanged, including for older report helpers. Only the
                # immediately following fixed marker can describe this snapshot; never copy a log suffix.
                active['phase_line'] = n + 1 if batch and (not batch[1] or batch[1] in QUEUE_OPERATIONS) else -1
            if (len(line) < MAX_LINE and msg == 'OpenGL worker phase: post-call glFinish check'
                    and active.get('phase_line') == n):
                active['postcheck'] = True
            if msg.startswith('each OpenGL call was being checked:'):
                active['checked'] = True
    return result


def build_url(log_text, title, log_name, user=None, nick=''):
    """the new-issue link, at most MAX_URL characters: the oldest tail lines go first when it is too long"""
    # scrubbed whole before the 300-character cut, so a cut can't leave half a nickname or key the scrub misses
    lines = [scrub(l.rstrip(), user, nick)[:MAX_LINE] for l in log_text.splitlines() if l.strip()]
    crash = graphics_crash(lines)
    details = None
    if crash:
        header_slice, dll, details = crash
        lines = lines[header_slice]  # never take headers out of a free-form crash dump
        # Do not reintroduce paths, registers, thread names or command buffers via the tail or fatal message.
        if title.startswith(('Error: ' + DRIVER_ERROR, DRIVER_ERROR)):
            title = 'Error: ' + DRIVER_ERROR + ((' (' + dll + ').') if dll else '.')
    header = [l for l in lines[:400] if HEADER.match(l)][:8]
    tail = [] if crash else [l for l in lines if not HEADER.match(l) and not NOISE.match(l)][-TAIL:]
    title = scrub(title, user, nick).strip()[:120] or 'Problem report'
    if crash:
        attachment = ('Do not attach a full log or dump or rerun the game for this report. '
                      'If an issue already exists for this session, add only recorded driver details there.')
    else:
        attachment = 'Please also drag the full `%s` into this box (its folder opened next to this page).' % log_name
    while True:
        body = ('**What were you doing when it happened?**\n\n\n'
                '**Error**\n```\n%s\n```\n**System**\n```\n%s\n```\n**%s**\n```\n%s\n```\n'
                '%s Your user name and nickname were removed from the lines above.\n'
                % (title, '\n'.join(header), 'Graphics crash details' if crash else 'Last log lines',
                   '\n'.join(details if crash else tail), attachment))
        url = NEW_ISSUE + '?' + urllib.parse.urlencode({'labels': 'bug', 'title': title, 'body': scrub(body, user, nick)},
                                                       quote_via=urllib.parse.quote)
        if len(url) <= MAX_URL: return url
        if tail: tail = tail[max(1, len(tail) // 8):]
        elif header: header.pop()   # large encoded headers must not truncate the crash details or the URL
        else: return re.sub(r'%.?$', '', url[:MAX_URL])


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


def graphics_selftest():
    import pathlib, tempfile

    # In a source checkout, fail if either replay table changes without updating the allowlist.
    runtime = pathlib.Path(__file__).resolve().parents[1] / 'runtime'
    if (runtime / 'glq.c').is_file() and (runtime / 'glq_gen.c').is_file():
        def table(file, name):
            src = (runtime / file).read_text(encoding='utf-8')
            return re.search(r'\b' + name + r'\s*\[\s*\]\s*=\s*\{(.*?)\};', src, re.S)[1]
        # Compare all literals/identifiers, not only names matching the current runtime label syntax.
        manual = re.findall(r'\{\s*\w+\s*,\s*"([^"]*)"\s*\}', table('glq.c', 'manual'))
        ops = '\n'.join(line for line in table('glq_gen.c', 'ops').splitlines() if not line.lstrip().startswith('#'))
        generated = re.findall(r'\bOP\s*\(\s*(\w+)\s*\)', ops, re.ASCII)
        assert manual and generated and set(manual + generated) == QUEUE_OPERATIONS, 'GL replay allowlist drift'

    def sample(card, offset, signal, state):
        return [
            '[   0.00] SwitchRecomp - Test',
            '[   0.01] OpenGL: ' + card,
            '*** Crash (signal %s) at host pc=private-pc, access to private-address ***' % signal,
            '[   1.01]   in nvoglv64.dll +%s, on a runtime thread (GPU, audio or window)' % offset,
            '[   1.01]   OpenGL thread: 0.3 KB queued, ' + state,
            '[   1.01]   each OpenGL call was being checked: private diagnostic text',
            '[   1.01]   thread 42 (private-thread-name)',
            '[   1.01] system: private-forged-header',
        ] + ['[   1.01]     #%d runtime+aaa 16 bytes private-payload' % n for n in range(100)] + [
            r'[   1.02]   crash dump written: C:\Users\Private Person\private-trace.dmp',
            '[   1.02] FATAL: ' + DRIVER_ERROR + ' (nvoglv64.dll).']

    old = sample('old card', 'bb', 1, 'idle')
    new = sample('test card', 'cc', -2, 'in a batch for 3 ms (call at runtime+aa), private-suffix')
    with tempfile.TemporaryDirectory() as td:
        p = pathlib.Path(td) / 'private-player-name.log'
        def printed_url(lines):
            p.write_text('\n'.join(lines), encoding='utf-8')
            out = subprocess.check_output([sys.executable, __file__, '--log', str(p), '--print'], text=True)
            url = out.splitlines()[-1]
            assert len(url) <= MAX_URL
            return url

        url = printed_url(old + new)
        prefix = 'in a batch for 3 ms (call at runtime+aa)'
        field = ', queued operation: '
        wait = ', the GPU thread waits on it for 9 ms (glGetError)'
        draw = 'glDrawElementsInstancedBaseVertexBaseInstance'
        def queue_body(state, prior=()):
            recent = sample('test card', 'cc', -2, state)
            link = printed_url(list(prior) + [l.replace('nvoglv64.dll', 'atio6axx.dll') for l in recent])
            body = urllib.parse.parse_qs(urllib.parse.urlsplit(link).query)['body'][0]
            assert 'private-' not in body and 'glGetError' not in body and 'glSecret' not in body
            return body

        for name, suffix in (('glBindBuffer', wait), (draw, '')):
            body = queue_body(prefix + field + name + suffix)
            assert ('OpenGL queue: in a batch (runtime+aa); queued operation: ' + name + ' (context only)') in body
        # A syntactically valid GL name such as glGetIntegerv is not necessarily a replay label.
        for suffix in ('', wait, field, field + 'glSecret', field + 'glGetIntegerv',
                       field + 'glBindBufferExtra', field + 'glBindBuffer(42)', field + 'glBindBuffer/private-value',
                       field + 'glBindBuffer, private-suffix', field + 'glBindBuffer' + wait + ' private-value'):
            body = queue_body(prefix + suffix)
            assert 'OpenGL queue: in a batch (runtime+aa)' in body and 'queued operation:' not in body
        # A separate fixed line after the same canonical queue record keeps older helpers compatible.
        marker = '[   1.01]   OpenGL worker phase: post-call glFinish check'
        def with_mark(state, *phase_lines, prior=(), insert=1):
            recent = sample('phase test', 'cc', -2, state)
            qi = next(i for i, l in enumerate(recent) if 'OpenGL thread: ' in l)
            recent[qi+insert:qi+insert] = phase_lines
            return urllib.parse.parse_qs(urllib.parse.urlsplit(printed_url(list(prior)+recent)).query)['body'][0]
        for state in (prefix, prefix+field+draw+wait):
            marked = with_mark(state,marker)
            assert 'OpenGL worker phase: post-call glFinish check (context only)' in marked
            assert 'glGetError' not in marked and ('queued operation: '+draw in marked)==(draw in state)
        for bad in (with_mark(prefix,marker+' and private-suffix'), with_mark(prefix,marker,insert=2),
                    with_mark(prefix,marker,insert=0), with_mark('idle',marker),
                    with_mark(prefix,marker+' '*MAX_LINE+'private-suffix'),
                    with_mark(prefix+field+'glSecret',marker),with_mark(prefix+field+draw),
                    with_mark(prefix,marker,'[ 1.01] OpenGL thread: idle')):
            assert 'OpenGL worker phase:' not in bad
        previous = sample('old card', 'bb', 1, prefix + field + draw)
        for state in ('idle' + field + draw, 'waiting for the driver lock' + field + draw,
                      'in a batch without a call' + field + draw,
                      prefix.replace('runtime+aa', 'private-module+aa') + field + draw,
                      prefix.replace('runtime+aa', 'runtime+0123456789abcdef') + field + draw,
                      prefix + ', private-text' + field + draw):
            body = queue_body(state, prior=previous)
            assert 'queued operation:' not in body and draw not in body
        # A 300-character clip after a valid name must not turn the prefix of an invalid label into a match.
        plain = '[   1.01]   OpenGL thread: 0.3 KB queued, ' + prefix + field + draw
        padded = prefix.replace('3 ms', '1' * (MAX_LINE - len(plain) + 1) + ' ms')
        assert 'queued operation:' not in queue_body(padded + field + draw + 'Extra')
    body = urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)['body'][0]
    assert len(url) <= MAX_URL and '**Graphics crash details**' in body
    assert 'Do not attach a full log or dump or rerun the game' in body and 'drag the full' not in body
    assert 'private-player-name.log' not in body
    for need in ('Signal: -2', 'Driver: nvoglv64.dll +cc', 'OpenGL queue: in a batch (runtime+aa)',
                 'Per-call check: active at crash', 'test card'):
        assert need in body, need
    for unwanted in ('+bb', 'old card', 'private-', 'Private Person', '#99', '16 bytes', 'at host pc='):
        assert unwanted not in body, unwanted

    def details(lines):
        log = '\n'.join(lines)
        url = build_url(log, last_error(log), 'game.log')
        assert len(url) <= MAX_URL
        return urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)['body'][0]

    # Trimming headers must not remove the diagnosis or split a percent-encoded character.
    crowded = new[:2] + ['[   0.01] system: ' + '\u2605' * 280] * 8 + new[2:]
    crowded_body = details(crowded)
    assert 'Driver: nvoglv64.dll +cc' in crowded_body and '\ufffd' not in crowded_body
    assert 'Your user name and nickname were removed' in crowded_body
    # A second fatal without details, an unknown/path-like driver, and a new non-driver failure must not
    # borrow previous structured details or echo unrecognized names.
    private = old + ['[   2.00] FATAL: ' + DRIVER_ERROR + r' (D:\private-driver\custom.dll).']
    assert 'No recognized crash details.' in details(private) and 'private-' not in details(private)
    assert '**Graphics crash details**' not in details(new + ['[   2.00] FATAL: unrelated error'])
    assert '**Graphics crash details**' not in details(['[   0.00] OpenJamboree setup test', 'failed to prepare'])
    idle = [x for x in new if 'call was being checked' not in x]
    idle = [x.replace('in a batch for 3 ms (call at runtime+aa), private-suffix', 'waiting for the driver lock') for x in idle]
    idle_body = details(idle)
    assert 'OpenGL queue: waiting for the driver lock' in idle_body
    assert 'runtime+aa' not in idle_body and 'Per-call check' not in idle_body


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
    graphics_selftest()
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
