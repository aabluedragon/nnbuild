// Drive a page in a headless browser over the DevTools protocol, with no npm packages.
//
//   node cdp.mjs <url> <outdir> <steps...>
//
// Environment:
//   CDP_CHROME        the browser program (default: google-chrome)
//   CDP_PORT          the port the browser's DevTools listen on (default: a random one from 9300 to 9799)
//   CDP_CHROME_FLAGS  more switches for it, separated by spaces
//   CDP_HOST_RULES    host names the browser is to find at given addresses, for example
//                     "MAP play.test 192.168.1.20" (the browser's --host-resolver-rules)
//   CDP_TOUCH=1       the page has a touch screen (a phone's), set before it loads
//   CDP_REAL_SIZE=1   do not fix the page at 1000x800; with a windowed browser
//                     (CDP_CHROME pointing at one that drops --headless) the
//                     page then changes size when it goes full screen
//   CDP_BROWSER=electron, CDP_ELECTRON=<program>
//                     use a bare Electron window instead (game/electron-shell).
//                     Useful where the installed Chrome is not allowed WebRTC:
//                     a Chrome with the policy WebRtcIPHandling set to
//                     disable_non_proxied_udp gathers no ICE candidates at all.
//   CDP_ELECTRON_X11=1  use the X11 display (e.g. Xvfb) for pointer lock
//                     and WebGL tests instead of the headless renderer
//   CDP_BROWSER_LOG=<file>  Electron's own error output (a page's process
//                     that dies says why there)
//   CDP_HANGSTACK=N   a page that stops answering for N seconds (a loop that
//                     never gives the browser a turn) is paused and its call
//                     stack logged ("[hang]" lines; function names when the
//                     program was linked with --profiling-funcs), then the
//                     run ends with exit code 3
//
// Steps:
//   sN            wait N seconds (may be fractional)
//   away:N        switch to a different tab for N seconds, then return
//   freeze:N      suspend the hidden game tab too, as under memory pressure
//   shot:name     save a screenshot as <outdir>/name.png
//   key:Name      press and release a key (Enter, Escape, ArrowUp, Space, ControlLeft, a letter ...);
//                 Mouse0 is the left mouse button on the game's picture (every game's Fire
//                 since NNBuild 1.0.33, which leaves both Ctrl keys free)
//   chord:ControlLeft+ShiftLeft+ArrowLeft  press a modified key, then release in reverse order
//   type:text     type text, one key at a time
//   down:Name / up:Name   hold / release a key
//   hold:Name:N   press a key, hold it N seconds, release it (a press that must not be
//                 missed on a busy machine, or a key held to walk or to fire)
//   click:x,y     click the page at x,y; click:<css selector> clicks the middle of that element
//   eval:js       evaluate JavaScript in the page and log the result
//   wait:js[:secs]  wait until the JavaScript expression is true (default 60 s)
//   reload        reload the page (the browser profile, and so its storage, stays)
//   leave-at:text  close the game as soon as the local host logs text
//   level-at:text  send the local Blood host to E1M2 when it logs text
//   file:sel=path[|path...]  choose local files in a file input
//   profile:N     sample the page for N seconds and log where the time went
//   tap:x,y       tap coordinates or a CSS selector (CDP_TOUCH=1)
//   insert:text   insert phone keyboard text without a physical keydown
//   tdown:x,y / tmove:x,y / tup   a finger lands, moves (in steps), lifts
//   drag:x1,y1,x2,y2[,secs]       a finger lands, slides over secs (default 0.6), lifts
// The page's console output and errors go to <outdir>/console.txt.
import { spawn } from 'node:child_process';
import { mkdirSync, mkdtempSync, readFileSync, writeFileSync, appendFileSync, rmSync, openSync, statSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const [url, outdir, ...steps] = process.argv.slice(2);
mkdirSync(outdir, { recursive: true });
const consolePath = `${outdir}/console.txt`;
writeFileSync(consolePath, '');
const log = line => appendFileSync(consolePath, line + '\n');

const port = Number(process.env.CDP_PORT) || 9300 + Math.floor(Math.random() * 500);
const profile = mkdtempSync(join(tmpdir(), 'nnb-browser-'));   // a throwaway profile, removed at the end
const electron = process.env.CDP_BROWSER === 'electron';
const chrome = electron ? spawn(process.env.CDP_ELECTRON, [
    new URL('./game/electron-shell', import.meta.url).pathname, `--remote-debugging-port=${port}`,
    '--no-sandbox',
    ...(process.env.CDP_ELECTRON_X11 === '1' ? ['--ozone-platform=x11']
                                             : ['--ozone-platform=headless', '--disable-gpu']),
    ...(process.env.CDP_CHROME_FLAGS || '').split(' ').filter(Boolean),
    ...(process.env.CDP_HOST_RULES ? [`--host-resolver-rules=${process.env.CDP_HOST_RULES}`] : []),
], { stdio: ['ignore', 'ignore', process.env.CDP_BROWSER_LOG ? openSync(process.env.CDP_BROWSER_LOG, 'w') : 'ignore'],
    env: { ...process.env, CDP_PROFILE: profile } }) : spawn(process.env.CDP_CHROME || 'google-chrome', [
    '--headless=new', `--remote-debugging-port=${port}`, `--user-data-dir=${profile}`,
    '--no-first-run', '--no-default-browser-check', '--disable-gpu', '--use-angle=swiftshader',
    '--enable-unsafe-swiftshader', '--autoplay-policy=no-user-gesture-required',
    '--window-size=1000,800', '--disable-extensions', '--mute-audio',
    ...(process.env.CDP_CHROME_FLAGS || '').split(' ').filter(Boolean),
    ...(process.env.CDP_HOST_RULES ? [`--host-resolver-rules=${process.env.CDP_HOST_RULES}`] : []),
    'about:blank',
], { stdio: 'ignore' });

const sleep = ms => new Promise(r => setTimeout(r, ms));
async function target() {
    for (let i = 0; i < 100; i++) {
        try {
            const list = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
            const page = list.find(t => t.type === 'page');
            if (page) return page.webSocketDebuggerUrl;
        } catch { /* not up yet */ }
        await sleep(200);
    }
    throw new Error('Chrome did not start');
}

const keyInfo = name => {
    const table = {
        Enter: [13, 'Enter', '\r'], Escape: [27, 'Escape'], Space: [32, 'Space', ' '], Tab: [9, 'Tab'],
        Backspace: [8, 'Backspace'], Delete: [46, 'Delete'],
        ArrowUp: [38, 'ArrowUp'], ArrowDown: [40, 'ArrowDown'], ArrowLeft: [37, 'ArrowLeft'], ArrowRight: [39, 'ArrowRight'],
        ControlLeft: [17, 'ControlLeft'], ControlRight: [17, 'ControlRight'], AltLeft: [18, 'AltLeft'],
        ShiftLeft: [16, 'ShiftLeft'], ShiftRight: [16, 'ShiftRight'],
        Backquote: [192, 'Backquote', '`'], Minus: [189, 'Minus', '-'], Equal: [187, 'Equal', '='],
        PageUp: [33, 'PageUp'], PageDown: [34, 'PageDown'], Home: [36, 'Home'], End: [35, 'End'],
        F1: [112, 'F1'], F2: [113, 'F2'], F3: [114, 'F3'], F5: [116, 'F5'], F6: [117, 'F6'], F7: [118, 'F7'], F9: [120, 'F9'], F10: [121, 'F10'],
    };
    if (table[name]) {
        const [vk, code, text] = table[name];
        const key = text === undefined ? code.replace(/^(Control|Shift|Alt)(Left|Right)$/, '$1')
                                       : code === 'Enter' ? 'Enter' : text;
        return {vk, code, key, text};
    }
    // A letter or a digit: w, or as a browser names its key, KeyW (Digit1: 1).
    const named = /^(?:Key([A-Z])|Digit([0-9]))$/.exec(name);
    const ch = named ? (named[1] || named[2]).toLowerCase() : name.length === 1 ? name : '?';
    const upper = ch.toUpperCase();
    const isDigit = /[0-9]/.test(ch);
    return { vk: upper.charCodeAt(0), code: isDigit ? `Digit${ch}` : `Key${upper}`, key: ch, text: ch };
};

let ws, nextId = 1;
const hang = { secs: parseFloat(process.env.CDP_HANGSTACK || '0'), paused: false };
const pending = new Map();
function send(method, params = {}) {
    const id = nextId++;
    ws.send(JSON.stringify({ id, method, params }));
    return new Promise((resolve, reject) => pending.set(id, { resolve, reject }));
}

try {
    ws = new WebSocket(await target());
    await new Promise((resolve, reject) => { ws.onopen = resolve; ws.onerror = reject; });
    ws.onmessage = ev => {
        const msg = JSON.parse(ev.data);
        if (msg.id && pending.has(msg.id)) {
            const p = pending.get(msg.id); pending.delete(msg.id);
            msg.error ? p.reject(new Error(msg.error.message)) : p.resolve(msg.result);
        } else if (msg.method === 'Runtime.consoleAPICalled') {
            log(`[${msg.params.type}] ` + msg.params.args.map(a => a.value ?? a.description ?? '').join(' '));
        } else if (msg.method === 'Runtime.exceptionThrown') {
            const d = msg.params.exceptionDetails;
            log(`[exception] ${d.text} ${d.exception?.description ?? ''} @${d.url ?? ''}:${d.lineNumber ?? ''}`);
        } else if (msg.method === 'Inspector.targetCrashed' || msg.method === 'Inspector.detached') {
            log(`[crashed] ${msg.method} ${JSON.stringify(msg.params || {})}`);
        } else if (msg.method === 'Debugger.paused' && hang.paused) {
            for (const f of msg.params.callFrames)
                log(`[hang]   ${f.functionName || '(anonymous)'} ${(f.url || '').split('/').pop()}:${f.location.lineNumber}:${f.location.columnNumber ?? ''}`);
            process.exit(3);
        } else if (msg.method === 'Log.entryAdded') {
            log(`[log:${msg.params.entry.level}] ${msg.params.entry.text} ${msg.params.entry.url ?? ''}`);
        }
    };
    await send('Runtime.enable'); await send('Log.enable'); await send('Page.enable');
    // The page's process gone (a crash, out of memory) or the browser closed:
    // said, and the run ends (the steps waiting for an answer would wait for ever).
    send('Inspector.enable').catch(() => {});
    ws.onclose = () => { log('[closed] the browser closed the DevTools connection'); process.exit(4); };
    if (hang.secs > 0) {
        await send('Debugger.enable');
        let lastAnswer = Date.now(), asking = false;
        setInterval(() => {
            if (hang.paused) return;
            if (!asking) {
                asking = true;
                send('Runtime.evaluate', { expression: '1' }).then(() => { lastAnswer = Date.now(); asking = false; }, () => { asking = false; });
            }
            if (Date.now() - lastAnswer > hang.secs * 1000) {
                hang.paused = true;
                log(`[hang] the page has not answered for ${hang.secs} s: where it is`);
                ws.send(JSON.stringify({ id: nextId++, method: 'Debugger.pause' }));
            }
        }, 500).unref();
    }
    // A fixed page size, so that click positions and screenshots are the same
    // everywhere. CDP_REAL_SIZE=1 leaves the size to the browser's window: a
    // page that goes full screen is then really resized, which a fixed size hides.
    if (!process.env.CDP_REAL_SIZE)
        await send('Emulation.setDeviceMetricsOverride', { width: 1000, height: 800, deviceScaleFactor: 1, mobile: false });
    if (process.env.CDP_TOUCH)
        await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
    // "init:js" steps run in the page before any of its own scripts.
    for (const step of steps)
        if (step.startsWith('init:')) await send('Page.addScriptToEvaluateOnNewDocument', { source: step.slice(5) });
    await send('Page.navigate', { url });

    let modifiers = 0;
    const press = async (type, name) => {
        if (name === 'Mouse0') {   // the left mouse button, in the middle of the canvas
            const r = await send('Runtime.evaluate', { returnByValue: true, expression:
                `(() => { const b = (document.querySelector('canvas') || document.body).getBoundingClientRect(); return [b.left + b.width / 2, b.top + b.height / 2]; })()` });
            const [x, y] = r.result.value;
            await send('Input.dispatchMouseEvent', { type: type === 'down' ? 'mousePressed' : 'mouseReleased', x, y, button: 'left', buttons: type === 'down' ? 1 : 0, clickCount: 1 });
            return;
        }
        const k = keyInfo(name);
        const bit = {ControlLeft: 2, ControlRight: 2, ShiftLeft: 8, ShiftRight: 8, AltLeft: 1}[name] || 0;
        if (type === 'down') modifiers |= bit;
        else modifiers &= ~bit;
        const text = modifiers & 3 ? '' : k.text;
        await send('Input.dispatchKeyEvent', {
            type: type === 'down' ? (text ? 'keyDown' : 'rawKeyDown') : 'keyUp', modifiers,
            windowsVirtualKeyCode: k.vk, nativeVirtualKeyCode: k.vk, code: k.code, key: k.key,
            ...(type === 'down' && text ? { text } : {}),
        });
    };
    async function point(arg) {
        if (/^[0-9.]+,[0-9.]+$/.test(arg)) return arg.split(',').map(Number);
        const r = await send('Runtime.evaluate', { returnByValue: true, expression:
            `(() => { const b = document.querySelector(${JSON.stringify(arg)}).getBoundingClientRect(); return [b.left + b.width / 2, b.top + b.height / 2]; })()` });
        if (!r.result.value) throw Error('Could not locate ' + arg);
        return r.result.value;
    }
    let fingerAt = [0, 0];
    for (const step of steps) {
        const colon = step.indexOf(':');
        const cmd = colon < 0 ? step : step.slice(0, colon), arg = colon < 0 ? '' : step.slice(colon + 1);
        if (cmd === 'init') continue;
        if (/^s[0-9.]+$/.test(step)) await sleep(parseFloat(step.slice(1)) * 1000);
        else if (cmd === 'away' || cmd === 'freeze') {
            const hidden = async () => (await send('Runtime.evaluate', {expression:'document.hidden'})).result.value;
            const {targetId} = await send('Target.createTarget', {url:'about:blank', background:false});
            try {
                for (let i = 0; i < 30 && !await hidden(); ++i) await sleep(50);
                if (!await hidden()) throw Error('Game tab was not hidden');
                log(`[away] ${cmd} ${arg} seconds`);
                if (cmd === 'freeze') await send('Page.setWebLifecycleState', {state:'frozen'});
                await sleep(Number(arg) * 1000);
                if (cmd === 'freeze') await send('Page.setWebLifecycleState', {state:'active'});
                await send('Page.bringToFront');
                log('[away] back');
            } finally {
                await send('Target.closeTarget', {targetId});
            }
        } else if (cmd === 'shot') {
            const shot = await send('Page.captureScreenshot', { format: 'png' });
            writeFileSync(`${outdir}/${arg}.png`, Buffer.from(shot.data, 'base64'));
        } else if (cmd === 'key') { await press('down', arg); await sleep(120); await press('up', arg); await sleep(250); }
        else if (cmd === 'chord') {
            const keys = arg.split('+');
            for (const key of keys) await press('down', key);
            await sleep(100);
            for (const key of keys.reverse()) await press('up', key);
            await sleep(150);
        }
        else if (cmd === 'insert') await send('Input.insertText', {text:arg});
        else if (cmd === 'type') {
            // type:<text>  typed one key at a time, as a player would (an address, a name)
            for (const ch of arg) {
                const special = { '.': [190, 'Period', 0], ':': [186, 'Semicolon', 8], '[': [219, 'BracketLeft', 0], ']': [221, 'BracketRight', 0], '-': [189, 'Minus', 0] }[ch];
                const k = special ? { vk: special[0], code: special[1], key: ch, text: ch } : keyInfo(ch);
                const common = { windowsVirtualKeyCode: k.vk, nativeVirtualKeyCode: k.vk, code: k.code, key: k.key, modifiers: special ? special[2] : 0 };
                const shift = { windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16, code: 'ShiftLeft', key: 'Shift' };
                if (common.modifiers) { await send('Input.dispatchKeyEvent', { type: 'rawKeyDown', modifiers: 8, ...shift }); await sleep(60); }
                await send('Input.dispatchKeyEvent', { type: 'keyDown', text: k.text, ...common });
                await sleep(100);
                await send('Input.dispatchKeyEvent', { type: 'keyUp', ...common });
                if (common.modifiers) { await sleep(60); await send('Input.dispatchKeyEvent', { type: 'keyUp', ...shift }); }
                await sleep(100);
            }
        }
        else if (cmd === 'hold') {
            const [name, seconds] = arg.split(':');
            await press('down', name); await sleep(parseFloat(seconds || '0.3') * 1000); await press('up', name); await sleep(250);
        }
        else if (cmd === 'tap' || cmd === 'tdown' || cmd === 'tmove' || cmd === 'tup' || cmd === 'drag') {
            // A finger: id 1, one at a time. tmove slides from where it was in a few steps.
            const at = cmd === 'tap' ? await point(arg) : arg ? arg.split(',').map(Number) : [];
            const finger = (type, x, y) => send('Input.dispatchTouchEvent', { type, touchPoints: type === 'touchEnd' ? [] : [{ x, y, id: 1 }] });
            const slide = async (x0, y0, x1, y1, secs) => {
                const n = Math.max(2, Math.round(secs * 30));
                for (let i = 1; i <= n; i++) { await finger('touchMove', x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n); await sleep(secs * 1000 / n); }
            };
            if (cmd === 'tap') { await finger('touchStart', at[0], at[1]); await sleep(120); await finger('touchEnd'); await sleep(250); }
            else if (cmd === 'tdown') { await finger('touchStart', at[0], at[1]); fingerAt = at; }
            else if (cmd === 'tmove') { await slide(fingerAt[0], fingerAt[1], at[0], at[1], 0.3); fingerAt = at; }
            else if (cmd === 'tup') await finger('touchEnd');
            else {
                await finger('touchStart', at[0], at[1]); await sleep(150);
                await slide(at[0], at[1], at[2], at[3], at[4] || 0.6); await sleep(150);
                await finger('touchEnd'); await sleep(250);
            }
        }
        else if (cmd === 'down') await press('down', arg);
        else if (cmd === 'up') await press('up', arg);
        else if (cmd === 'click') {
            // click:x,y or click:<css selector> (the middle of the element it finds)
            const [x, y] = await point(arg);
            for (const type of ['mousePressed', 'mouseReleased'])
                await send('Input.dispatchMouseEvent', { type, x, y, button: 'left', clickCount: 1 });
        } else if (cmd === 'leave-at' || cmd === 'level-at') {
            // Host admission can precede the client's first picture by
            // several ticks. Poll the host directly to catch that interval.
            const deadline = Date.now() + 30000;
            while (!readFileSync(process.env.CDP_HOST_LOG, 'utf8').includes(arg)) {
                if (Date.now() > deadline) throw Error('Host did not reach ' + arg);
                await sleep(2);
            }
            if (cmd === 'level-at') {
                if (!statSync(process.env.CDP_LEVEL_FIFO).isFIFO()) throw Error('Expected the local host command pipe');
                writeFileSync(process.env.CDP_LEVEL_FIFO, 'changelevel 1 2\n', { flag: 'r+' });
            } else {
                await send('Page.navigate', { url: 'about:blank' });
            }
            log('[' + cmd + '] ' + arg);
        } else if (cmd === 'reload') {
            // The answer can be lost when the page is already on its way out.
            try { await send('Page.reload', {}); }
            catch (err) { if (!/navigated or closed/.test(err.message)) throw err; }
        } else if (cmd === 'file') {
            // file:<css selector>=<path>[|<path>...]  puts local files into a file input, as a player choosing them would
            const eq = arg.indexOf('=');
            const doc = await send('DOM.getDocument', {});
            const node = await send('DOM.querySelector', { nodeId: doc.root.nodeId, selector: arg.slice(0, eq) });
            await send('DOM.setFileInputFiles', { nodeId: node.nodeId, files: arg.slice(eq + 1).split('|') });
        } else if (cmd === 'profile') {
            // Sample the page for N seconds and log where the time went.
            await send('Profiler.enable'); await send('Profiler.setSamplingInterval', { interval: 500 });
            await send('Profiler.start'); await sleep(parseFloat(arg || '2') * 1000);
            const { profile } = await send('Profiler.stop');
            const byId = new Map(profile.nodes.map(n => [n.id, n]));
            const self = new Map();
            const total = profile.samples.length || 1;
            for (const id of profile.samples) {
                const n = byId.get(id); const name = n.callFrame.functionName || '(anonymous)';
                self.set(name, (self.get(name) || 0) + 1);
            }
            const top = [...self.entries()].sort((a, b) => b[1] - a[1]).slice(0, 25);
            log(`[profile] ${total} samples; self time by function:`);
            for (const [name, count] of top) log(`[profile]   ${(100 * count / total).toFixed(1).padStart(5)}%  ${name}`);
            // The deepest stack seen most often, to show who calls whom.
            const parent = new Map();
            for (const n of profile.nodes) for (const c of n.children || []) parent.set(c, n.id);
            const stacks = new Map();
            for (const id of profile.samples) {
                const names = []; let cur = id;
                while (cur !== undefined && names.length < 14) { names.push(byId.get(cur).callFrame.functionName || '(anonymous)'); cur = parent.get(cur); }
                const key = names.join(' < '); stacks.set(key, (stacks.get(key) || 0) + 1);
            }
            for (const [key, count] of [...stacks.entries()].sort((a, b) => b[1] - a[1]).slice(0, 4))
                log(`[profile] stack ${(100 * count / total).toFixed(1)}%: ${key}`);
        } else if (cmd === 'cpu') {
            // cpu:<rate>  runs the page as on a computer <rate> times slower (1: normal speed)
            await send('Emulation.setCPUThrottlingRate', { rate: parseFloat(arg) || 1 });
            log(`[driver] CPU slowed ${arg}x`);
        } else if (cmd === 'eval') {
            const r = await send('Runtime.evaluate', { expression: arg, returnByValue: true, awaitPromise: true });
            log(`[eval] ${arg} => ${JSON.stringify(r.result?.value ?? r.result?.description ?? r.exceptionDetails?.text)}`);
        } else if (cmd === 'wait') {
            const m = arg.match(/^(.*?)(?::([0-9.]+))?$/s);
            const limit = Date.now() + (m[2] ? parseFloat(m[2]) : 60) * 1000;
            let ok = false;
            while (Date.now() < limit) {
                // Asked while the page loads anew, the question can go unanswered.
                const r = await send('Runtime.evaluate', { expression: m[1], returnByValue: true })
                    .catch(err => { if (/navigated or closed/.test(err.message)) return {}; throw err; });
                if (r.result?.value) { ok = true; break; }
                await sleep(250);
            }
            log(`[wait] ${m[1]} => ${ok ? 'true' : 'TIMED OUT'}`);
        } else log(`[driver] unknown step ${step}`);
    }
} catch (err) {
    log(`[driver] ${err.stack || err}`);
} finally {
    if (ws) ws.onclose = null;   // (the steps are done: this close is the driver's own)
    try { ws?.close(); } catch { /* closing */ }
    chrome.kill('SIGKILL');
    await sleep(300);
    try { rmSync(profile, { recursive: true, force: true }); } catch { /* best effort */ }
}
