#!/usr/bin/env python3
"""Join a private Blood server, fill the gameplay key queue and send a multiline chat."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlencode

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "tests/bots"))
import run as match


def check(folder, args):
    host = match.prepare("blood", folder) + ["--dedicated", "-quick", "-mp_dudes", "0"]
    match.connect("blood", host, [], 0, args.port)
    host.remove("--noweb")
    query = urlencode(dict(net="wt", join=f"127.0.0.1:{args.port}", bits=args.bits,
                           jspi=int(args.jspi), args="-pname Sender -masteraddr 127.0.0.1:9"))
    env = dict(os.environ, WORK=str(folder), WEB_GAME="blood", WEB_QUERY=query,
               WEB_EXPECT_BITS=str(args.bits), WEB_SECS="120",
               NNB_GRP=str((folder / "BLOOD.RFF").resolve()), WEB_DIR=str(args.dist.resolve()))
    expected = ["abcx\ndef"]
    steps = [
        'wait:logLines.some(s=>s.includes("You joined the game")):30', 's0.5',
        # Blood reads gameplay scancodes while printable characters can
        # accumulate in a separate 64-byte FIFO. Do not toggle the console.
        "type:" + "ad" * 37, "key:t", "wait:Module._nnb_web_editing()===1:2",
        "type:abc", "chord:ShiftLeft+Enter", "type:def", "key:ArrowUp", "type:x",
        "wait:Module._nnb_web_editing()===1:2", "shot:draft",
        "key:Enter", "wait:Module._nnb_web_editing()===0:2", "s0.5", "shot:sent",
        "key:t", "wait:Module._nnb_web_editing()===1:2", "type:cancel", "chord:ShiftRight+Enter",
        "wait:Module._nnb_web_editing()===1:2", "key:Escape", "wait:Module._nnb_web_editing()===0:2",
    ]
    if args.touch:
        env["CDP_TOUCH"] = "1"
        # A phone can send a cancelable beforeinput, a non-cancelable
        # beforeinput followed by input, or just an input event. No keydown
        # is required. Also test a physical keyboard with the field focused.
        steps += [
            'tap:#touch [data-code="KeyT"]',
            'wait:document.activeElement===typeField && Module._nnb_web_editing()===1:3',
            'insert:abx',
            # Android can move and shrink only the visual viewport. Keep
            # the picture and every editing key in the usable rectangle.
            "eval:Object.defineProperties(visualViewport,{height:{value:175,configurable:true},"
            "offsetTop:{value:25,configurable:true}});visualViewport.dispatchEvent(new Event('resize'))",
            "wait:[...document.querySelectorAll('#canvas, #touch .b')].every(e=>{"
            "const b=e.getBoundingClientRect();return !b.width || (b.top>=25 && b.bottom<=200)})"
            " && document.querySelector('#canvas').getBoundingClientRect().height>0:3",
            "shot:keyboard",
            'tap:#keyboardToggle',
            'wait:document.activeElement!==typeField && Module._nnb_web_editing()===1:3',
            "eval:delete visualViewport.height;delete visualViewport.offsetTop;"
            "visualViewport.dispatchEvent(new Event('resize'))",
            "wait:document.querySelector('#canvas').getBoundingClientRect().height>175:3",
            'tap:#keyboardToggle',
            'wait:document.activeElement===typeField && Module._nnb_web_editing()===1:3',
            # Android Back can restore the viewport with no blur event.
            # One tap should bring the keyboard back in that case too.
            "eval:Object.defineProperty(visualViewport,'height',{value:175,configurable:true});"
            "visualViewport.dispatchEvent(new Event('resize'))",
            "wait:document.querySelector('#playview').getBoundingClientRect().height===175:3",
            "eval:delete visualViewport.height;visualViewport.dispatchEvent(new Event('resize'))",
            'wait:document.activeElement!==typeField && touchTyping:3',
            'tap:#keyboardToggle',
            'wait:document.activeElement===typeField && Module._nnb_web_editing()===1:3',
            'tap:#touch .menu-keys [data-code="Backspace"]',
            'insert:cy', 'key:Backspace',
            'insert:dz',
            "eval:typeField.dispatchEvent(new InputEvent('beforeinput',"
            "{inputType:'deleteContentBackward',bubbles:true,cancelable:true}))",
            'insert:ew',
            "eval:typeField.dispatchEvent(new InputEvent('beforeinput',{inputType:'deleteContentBackward'}))",
            "eval:typeField.value='';typeField.dispatchEvent(new InputEvent('input',{inputType:'deleteContentBackward'}))",
            'insert:fv', "eval:document.execCommand('delete')",
            'chord:ShiftLeft+Enter', 'insert:gx',
            'tap:#touch .menu-keys [data-code="Backspace"]',
            # Android LatinIME can deliver input even when we canceled
            # beforeinput. Each pair deletes one character, even back to back.
            'insert:hxy',
            "eval:for(let i=0;i<2;i++){typeField.dispatchEvent(new InputEvent('beforeinput',"
            "{inputType:'deleteContentBackward',bubbles:true,cancelable:true}));"
            "typeField.value='';typeField.dispatchEvent(new InputEvent('input',"
            "{inputType:'deleteContentBackward',bubbles:true}))}",
            'shot:touch',
            'tap:#touch .menu-keys [data-code="Enter"]',
            'wait:document.activeElement!==typeField && Module._nnb_web_editing()===0:3', 's0.5',
            'key:Escape', 'wait:pointerWanted() && touchMenu && !touchTyping:3',
            'tap:#touch .menu-keys [data-code="Escape"]',
            'wait:!pointerWanted() && !touchMenu:3',
        ]
        expected.append("abcdef\ngh")
    processes = []
    try:
        match.launch(folder, host, processes)
        time.sleep(1)
        subprocess.run(["bash", HERE / "web_run.sh", "chat", *steps], env=env, check=True)
        run = Path((folder / "run-last.txt").read_text().strip())
        console = (run / "out/console.txt").read_text(errors="replace")
        log = (folder / "out.txt").read_text(errors="replace")
        requests = (run / "server.txt").read_text(errors="replace")
        # A browser without JSPI can fall back to the portable 32-bit module.
        if args.jspi and requests.rfind("GET /nblood-jspi.wasm") <= requests.rfind("GET /nblood.wasm"):
            raise RuntimeError("The browser did not run the JSPI build")
        waits = sum(step.startswith("wait:") for step in steps)
        if ("TIMED OUT" in console or console.count("[wait]") != waits
                or log.count("Sender: ") != len(expected)
                or any(log.count(f"Sender: {message}\n") != 1 for message in expected)):
            raise RuntimeError(f"Expected messages {expected!r}\n{console[-1000:]}\n{log[-900:]}")
        print("PASS Blood browser chat after movement, Shift+Enter, vertical editing, send and cancel"
              + (", keyboard fit and toggle, touch Backspace and menu Back" if args.touch else ""))
    finally:
        match.stop(processes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=35306)
    parser.add_argument("--dist", type=Path, default=ROOT / "dist/web-blood")
    parser.add_argument("--bits", type=int, choices=(32, 64), default=32)
    parser.add_argument("--jspi", action="store_true")
    parser.add_argument("--touch", action="store_true", help="also open touch chat and edit with phone and hardware keys")
    parser.add_argument("--work", type=Path, help="keep the logs and screenshots in a new directory")
    options = parser.parse_args()
    if options.jspi and options.bits != 32:
        parser.error("--jspi requires --bits 32")
    if options.work:
        check(options.work.resolve(), options)
    else:
        with tempfile.TemporaryDirectory() as work:
            check(Path(work), options)
