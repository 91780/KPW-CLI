"""Run the actual executable through local play and two independent TCP clients."""
from pathlib import Path
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

# CTest captures Python output on Windows, where inherited pipes may default to CP1252.
sys.stdout.reconfigure(encoding="utf-8")
sys.stderr.reconfigure(encoding="utf-8")

EXE = str(Path(sys.argv[1]).resolve())
HP = re.compile(r"\b([AB])：HP (-?\d+)/")
OWN = re.compile(r"你的手牌（\d+）:([^\r\n]+)")
OWN_CARD = re.compile(r"#(\d+) (攻击[一二三]级|防守[一二三]级)")
OPEN = "heroes warrior wizard\nheroes priest scientist\nstart\ndone\ndone\n"
WIN = os.name == 'nt'


def startup(seed, extra):
    p = subprocess.run([EXE, "--script", "--seed", str(seed)],
                       input=(OPEN + extra + "quit\n").encode(),
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=7, check=True)
    return p.stdout.decode("utf-8").replace("\r", "")


def samples():
    for seed in range(1, 120):
        text = startup(seed, "")
        hands = OWN.findall(text)
        if not hands or "轮到 A 出牌。" not in text:
            continue
        a = next(((number, name) for number, name in OWN_CARD.findall(hands[-1]) if name.startswith("攻击")), None)
        if not a:
            continue
        hit = startup(seed, f"final {a[0]}\n")
        if "轮到 B 出牌。" not in hit:    # round must not have ended
            continue
        b = next(((number, name) for number, name in OWN_CARD.findall(OWN.findall(hit)[-1]) if name.startswith("防守")), None)
        if b:
            return seed, a, b
    raise AssertionError("no seed with the two required independently selected cards")


class Terminal:
    def __init__(self, path, *args):
        self.path = path
        self.log = path.open("wb")
        self.p = subprocess.Popen([EXE, *args], stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT)
        self.pos = 0

    def send(self, line):
        self.p.stdin.write((line + "\n").encode())
        self.p.stdin.flush()

    def text(self):
        return self.path.read_bytes().decode("utf-8", "ignore").replace("\r", "")

    def await_text(self, needle, seconds=9):
        stop = time.monotonic() + seconds
        while time.monotonic() < stop:
            t = self.text()
            idx = t.find(needle, self.pos)
            if idx >= 0:
                self.pos = idx + len(needle)
                return t
            if self.p.poll() is not None:
                break
            time.sleep(.035)
        raise AssertionError(f"did not find {needle!r}:\n{self.text()[-3500:]}")

    def close(self):
        if self.p.poll() is None:
            try:
                self.send("quit")
                self.p.wait(timeout=3)
            except (OSError, subprocess.TimeoutExpired):
                self.p.terminate()
                self.p.wait(timeout=3)
        self.log.close()


seed, (a, attack_name), (b, defense_name) = samples()
baseline = startup(seed, "")
before_hp = dict(HP.findall(baseline))["B"]
damage = {"攻击一级":10,"攻击二级":15,"攻击三级":25}[attack_name]
after_hit = int(before_hp) - damage
text = startup(seed, f"final {a}\nfinal {b}\n")
assert "未执行：" not in text, text[-2500:]
assert f"B：HP {after_hit}/" in text
assert "回复 " in text and "轮到 A 出牌。" in text
print(f"local complete: seed={seed}; A final {a} ({attack_name}); B HP {before_hp} -> {after_hit}; B final {b} ({defense_name})")

def terminal_client(binary, seed, script, *, columns=96, rows=28):
    """Run a local game through a real PTY (Windows is covered by pipe tests)."""
    if os.name == "nt":
        return
    import errno
    import fcntl
    import pty
    import select
    import struct
    import termios
    import time

    master, slave = pty.openpty()
    try:
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))
        try:
            proc = subprocess.Popen(
                [str(binary), "--local", "--seed", str(seed)], stdin=slave, stdout=slave, stderr=slave,
                env={**os.environ, "TERM": "xterm"},
            )
        finally:
            os.close(slave)
        buf = b""

        def expect(fragment):
            nonlocal buf
            needle = fragment.encode("utf-8")
            end = time.monotonic() + 8
            while needle not in buf:
                remaining = end - time.monotonic()
                if remaining <= 0 or not select.select([master], [], [], max(0, remaining))[0]:
                    raise AssertionError(f"Expected {fragment!r}, got {buf.decode('utf-8', 'replace')!r}")
                try:
                    chunk = os.read(master, 16384)
                except OSError as exc:
                    if exc.errno != errno.EIO:
                        raise
                    chunk = b""
                if not chunk:
                    raise AssertionError(f"CLI exited waiting for {fragment!r}: {buf.decode('utf-8', 'replace')!r}")
                buf += chunk
            before, buf = buf.split(needle, 1)
            return before.decode("utf-8", "replace")

        def send(s):
            os.write(master, s.encode("utf-8"))

        try:
            script(send, expect)
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=5)
    finally:
        os.close(master)

def arrow_game(send, expect):
    def handoff(seat):
        expect(f"请把终端交给玩家 {seat}")
        send("\r")
        return expect(f"{seat}> ")

    handoff("A")
    send("heroes warrior wizard\r")
    handoff("B")
    send("heroes priest scientist\r")
    handoff("A")
    send("start\r")
    expect("卡牌王 1.2 CLI")
    draw = expect("A> ")
    protected = next(i for i in re.findall(r"#(\d+) ", OWN.findall(draw)[-1]) if i != a)
    send(f"drawmove {protected}\r")
    expect("卡牌王 1.2 CLI")
    expect("A> ")
    send("done\r")
    handoff("B")
    send("done\r")
    play = handoff("A")
    assert "轮到 A 出牌。" in play and dict(HP.findall(play))["B"] == before_hp, play
    ids = re.findall(r"#(\d+) ", OWN.findall(play)[-1])
    send("\x1b[A")
    expect("[手牌]")
    expect("A> ")
    send("\x1b[C")
    expect("[保护牌]")
    expect(f"{protected} ")
    expect("A> ")
    send("\x1b[C")
    expect("[英雄]")
    expect("战士")
    expect("A> ")
    send("\x1b[C")
    expect("[手牌]")
    expect("A> ")
    for _ in range(ids.index(a)):
        send("\x1b[B")
        expect("A> ")
    send(" ")
    expect(f"[√] {a} {attack_name}")
    expect("A> ")
    send("\r")
    shown = expect("回车确认同一动作")
    assert "预览（尚未出牌）" in shown and f"{attack_name}：伤害 {damage} 点" in shown, shown
    assert f"对手：当前 HP {before_hp}，预计 HP {after_hit}" in shown, shown
    assert "最近结算" not in shown and "你的手牌" not in shown, shown
    expect("A> ")
    send("\x1b")
    recovered = expect("A> ")
    assert re.search(r"A：HP [^\r\n]+← 当前出牌", recovered), recovered
    assert dict(HP.findall(recovered))["B"] == before_hp, recovered
    assert f"[√] {a} {attack_name}" in recovered, recovered
    send("\r")
    expect("回车确认同一动作")
    expect("A> ")
    send("\r")
    applied = handoff("B")
    assert "轮到 B 出牌。" in applied and dict(HP.findall(applied))["B"] == str(after_hit), applied
    assert re.search(r"B：HP [^\r\n]+← 当前出牌", applied), applied
    print("local PTY: arrow selection, protection and hero pages, preview, same action confirmed")


terminal_client(EXE, seed, arrow_game)

def keyboard_feedback(send, expect, *, compact=False):
    """Replay the Linux playtest, including the small terminal and cross-zone selection."""
    def command(command, seat):
        send(command + "\r")
        expect("卡牌王 1.2 CLI")
        return expect(f"{seat}> ")

    def handoff(seat):
        expect(f"请把终端交给玩家 {seat}")
        send("\r")
        return expect(f"{seat}> ")

    def press(key, seat):
        send(key)
        return expect(f"{seat}> ")

    def choose(id, zone, seat):
        frame = press("\x1b[A", seat)
        if zone == "保护牌":
            frame = press("\x1b[C", seat)
        active = frame[frame.rfind("\x1b[2J"):]
        assert f"[{zone}]" in active, active
        options = re.findall(r"^ (?:> |  )(?:\[√\] )?(\d+) ", active.replace("\r", ""), re.M)
        index = options.index(str(id))
        for _ in range(index):
            press("\x1b[B", seat)
        return press(" ", seat)

    handoff("A")
    send("heroes warrior wizard\r")
    handoff("B")
    send("heroes priest scientist\r")
    handoff("A")
    command("hp 35", "A")
    command("start", "A")
    command("drawmove 19", "A")
    selected = choose(50, "手牌", "A")
    assert "[√] 50 偷子" in selected
    plain_enter = press("\r", "A")
    assert "回车不会打出选中的牌" in plain_enter and "Ctrl+G" in plain_enter, plain_enter
    assert "回车预览" not in plain_enter and "[√] 50 偷子" in plain_enter, plain_enter
    drew_eggplant = press("u", "A")
    assert "#55 变身茄子" in drew_eggplant and "#50 偷子" not in OWN.findall(drew_eggplant)[-1]
    send("\x07")
    draw_b = handoff("B")
    assert "摸牌：" in draw_b
    command("drawmove 34", "B")
    send("done\r")
    handoff("A")
    choose(55, "手牌", "A")
    eggplant = press("u", "A")
    assert "请选择要模仿的对手原始英雄" in eggplant and "1 牧师" in eggplant and "2 科学家" in eggplant, eggplant
    assert "你的手牌" not in eggplant and "未执行：" not in eggplant
    cancelled = press("\x1b", "A")
    assert "[√] 55 变身茄子" in cancelled and "临时牧师" not in cancelled, cancelled
    press("u", "A")
    transformed = press("\r", "A")
    assert "的变身茄子变成临时牧师" in transformed and "#55 变身茄子" not in OWN.findall(transformed)[-1]
    selected_card = choose(37, "手牌", "A")
    assert "[√] 37 " in selected_card
    protected = press("\x1b[C", "A")
    assert "[保护牌]" in protected and "19 双向攻击一级" in protected
    press(" ", "A")
    press("\r", "A")
    returned = press("\x1b", "A")
    assert "[√] 19 双向攻击一级" in returned, returned
    returned = press("\x1b[D", "A")
    assert "[√] 37 " in returned, returned
    press("\r", "A")
    send("\r")
    b_play = handoff("B")
    choose(69, "手牌", "B")
    hero = press("\x1b[B", "B")
    assert " > 2 科学家" in hero, hero
    assigned = press(" ", "B")
    assert "2技能牌 → 科学家（反转并重算对手上一回合的第二批出牌）" in assigned, assigned
    if compact:
        import unicodedata
        frame = assigned.split("\x1b[2J")[-1] + "B> "
        frame = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", frame).replace("\r", "")
        display = frame.splitlines()
        def combined_width(line):
            return sum(0 if unicodedata.combining(ch) else
                       2 if unicodedata.east_asian_width(ch) in ("W", "F") else 1
                       for ch in line.expandtabs(8))
        height = sum(max(1, (combined_width(line) + 79) // 80) for line in display)
        assert height <= 24, (height, frame)
        assert "第 1 轮，第 2 回合" in frame, frame
        assert set(dict(HP.findall(frame))) == {"A", "B"}, frame
        assert dict(HP.findall(frame)) == dict(HP.findall(b_play)), frame
        assert re.search(r"B[^\n]*←[^\n]*当前出牌", frame), frame
        assert "2技能牌 → 科学家" in frame and "[手牌]" in frame, frame
        report = next((i for i, line in enumerate(display) if "最近结算" in line), None)
        assert report is not None, frame
        if report is not None:
            events = []
            for line in display[report + 1:]:
                if not line.startswith("  "):
                    break
                events.append(line)
            assert len(events) <= 4, events
    press("u", "B")
    send("end\r")
    handoff("A")
    send("final 1 39\r")
    handoff("B")
    command("use 60", "B")
    choose(54, "手牌", "B")
    copy = press("u", "B")
    assert "分身：请选择要模仿的另一张牌" in copy and "保护位 #34 防守三级" in copy, copy
    press("\x1b[B", "B")
    copied = press("\r", "B")
    assert "#54 防守三级" in OWN.findall(copied)[-1], copied
    choose(30, "手牌", "B")
    turn_four = press("\r", "B").split("\x1b[2J")[-1]
    assert len(turn_four.splitlines()) <= 28, turn_four
    assert "你：当前 HP 5，预计 HP 25" in turn_four and "对手：当前 HP 15，预计 HP -5" in turn_four
    assert "抵御 10 点伤害" in turn_four and "回复 10 点 HP" in turn_four and "两败俱伤：伤害 20 点" in turn_four
    assert "最近结算" not in turn_four and "回车确认同一动作" in turn_four and "Esc 返回选牌" in turn_four
    send("\r")
    applied = handoff("A")
    assert dict(HP.findall(applied)) == {"A": "-5", "B": "25"}, applied
    cleanup = command("discard 57", "A")
    assert "如果还有下一轮，由 B 先手" in cleanup and "下轮先手 B" not in cleanup
    if compact:
        assert "Ctrl+G" in cleanup and "完成整理" in cleanup
        send("log\r")
        expect("公开战报（第 1 /")
        expect("回车返回牌桌")
        time.sleep(1.2)  # leave the log page open through a refresh tick
        send("log 2\r")
        older = expect("公开战报（第 2 /")
        assert "最近结算（完整战报：log）：" not in older, older
        expect("回车返回牌桌")
        send("\r")
        expect("完成整理")
        expect("A> ")
    send("done\r")
    handoff("B")
    send("\x07" if compact else "done\r")
    expect("结果：B 获胜。")
    print("local PTY 80x24: normal selection fits, done and Ctrl+G finish cleanup, B still wins" if compact else "local PTY 96x28: draw shortcut, Eggplant and Copy targets, preserved hand + protection, skill binding, short defense preview, full result")

terminal_client(EXE, 167, keyboard_feedback)
terminal_client(EXE, 167, lambda send, expect: keyboard_feedback(send, expect, compact=True), columns=80, rows=24)

def keyboard_steal(send, expect):
    """The target screen must not show or accept private opponent card identities."""
    def handoff(seat):
        expect(f"请把终端交给玩家 {seat}")
        send("\r")
        return expect(f"{seat}> ")

    def press(key):
        send(key)
        return expect("A> ")

    handoff("A")
    send("heroes warrior wizard\r")
    handoff("B")
    send("heroes priest scientist\r")
    handoff("A")
    send("start\r")
    expect("摸牌：")
    expect("A> ")
    send("done\r")
    handoff("B")
    send("done\r")
    original = handoff("A")
    assert "对手手牌（5）: 5 张背面朝上" in original, original
    press("\x1b[A")
    press("\x1b[B")
    press("\x1b[B")
    assert "[√] 46 顺手牵羊" in press(" ")
    cost = press("u")
    assert "选一张牌作为费用" in cost and " > 手牌 #23 双向攻击三级" in cost and "#46 " not in cost, cost
    opponent = press("\r")
    assert "随机拿一张背面朝上的对手手牌" in opponent and "费用 #23" in opponent, opponent
    assert re.findall(r"#(\d+)", opponent) == ["23"], opponent
    returned = press("\x1b")
    assert "[√] 46 顺手牵羊" in returned and "#23 双向攻击三级" in returned
    press("u")
    press("\r")
    result = press("\r")
    assert re.search(r"对手手牌（4）: 4 张背面朝上", result), result
    assert "#23 " not in OWN.findall(result)[-1] and "#46 " not in OWN.findall(result)[-1], result
    assert "本回合已实际出牌" in result and "未执行：" not in result, result
    print("local PTY: Steal cost and blind target, Escape refunds pending choices, opponent hidden IDs stay hidden")

terminal_client(EXE, 1, keyboard_steal)


with socket.socket() as vacant:
    vacant.bind(("127.0.0.1", 0))
    port = str(vacant.getsockname()[1])
with tempfile.TemporaryDirectory() as work:
    home = Path(work)
    host = Terminal(home / "host.log", "--host", "--bind", "127.0.0.1", "--port", port, "--code", "784129", "--seed", str(seed))
    guest = None
    try:
        host.await_text("等待玩家 B")
        invalid = subprocess.run([EXE,"--join","127.0.0.1","--port",port,"--code","784120"],
                                 input=b"", stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=7)
        assert invalid.returncode != 0 and "房间码" in invalid.stderr.decode("utf-8")
        guest = Terminal(home/"guest.log", "--join", "127.0.0.1", "--port", port, "--code", "784129")
        guest.await_text("B> ")
        host.await_text("A> ")
        host.send("heroes warrior wizard")
        host.await_text("A> ")
        guest.send("heroes priest scientist")
        guest.await_text("B> ")
        host.send("start")
        host.await_text("摸牌：")
        host.send("done")
        host.await_text("A> ")
        guest.send("done")
        guest.await_text("轮到 A 出牌。")
        host.send(f"preview {a}")
        host.await_text("预览")
        preview = host.await_text("A> ")
        assert "未执行：" not in preview
        assert dict(HP.findall(preview))["B"] == before_hp, "preview changed real HP"
        assert a in dict(OWN_CARD.findall(OWN.findall(preview)[-1])), "preview spent the active player's card"
        guest.await_text("B> ")
        guest.send("view")
        guest.await_text(f"B：HP {before_hp}/")
        guest.await_text("B> ")
        host.send("")
        host.await_text("轮到 B 出牌。")
        guest.send("view")
        guest.await_text(f"B：HP {after_hit}/")
        guest.send(f"preview {b}")
        guest.await_text("预览")
        preview = guest.await_text("B> ")
        assert dict(HP.findall(preview))["B"] == str(after_hit), "preview healed before confirmation"
        assert b in dict(OWN_CARD.findall(OWN.findall(preview)[-1]))
        guest.send("")
        guest.await_text("第 3 回合")
        host.send("view")
        host.await_text("第 3 回合")
        assert "未执行：" not in host.text() and "未执行：" not in guest.text()
        assert not re.search(rf"#{a}\s", guest.text()), "opponent private identity leaked"
        assert not re.search(rf"#{b}\s", host.text()), "opponent private identity leaked"
        print(f"LAN clients complete: port {port}; same attack and defense; incorrect room code rejected; no opponent private identifiers")
    finally:
        if guest:
            guest.close()
        host.close()


def first_batch_fixture():
    # Choose from the real shuffled starting hand, not an injected engine state.
    # The card must not be the last one (which would invoke the empty-hand rule).
    for seed in range(1, 120):
        ready = startup(seed, "")
        hands = OWN.findall(ready)
        if not hands or not re.search(r"第 1 轮，第 1 回合", ready):
            continue
        bomb = re.search(r"#(\d+) 8848[；\s]", hands[-1])
        if bomb and hands[-1].count("#") > 1:
            return seed, bomb[1]
    raise AssertionError("no opening hand with 8848 and another card")


def first_batch_local(seed, card):
    # This is --local, not --script: pass the terminal by pressing Enter at
    # every real handoff screen, including after ending without a second batch.
    commands = [
        "", "heroes warrior wizard", "", "heroes priest scientist",
        "", "start", "done", "", "done", "",
        "end", f"use {card}", "end", "", "quit",
    ]
    match = subprocess.run([EXE, "--local", "--seed", str(seed)],
                           input=("\n".join(commands) + "\n").encode(),
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=7, check=True)
    trace = match.stdout.decode("utf-8").replace("\r", "")
    assert trace.count("未执行：") == 1, trace[-4000:]
    rejection, continued = trace.split("未执行：", 1)
    assert "轮到 A 出牌。" in rejection and "第 1 轮，第 1 回合" in continued
    assert "请把终端交给玩家 B" in continued and "轮到 B 出牌。" in continued
    assert "第 1 轮，第 2 回合" in continued and "弃牌堆 1 张" in continued
    assert dict(HP.findall(continued)) == dict(HP.findall(rejection))
    assert "8848" in continued
    assert not re.search(r"[AB] 打出(?:双向)?(?:攻击|防守)[一二三]级", continued), continued
    print(f"--local first-batch-only: seed={seed}; end rejected before play; use {card} (8848) then end hands off to B unchanged HP")


def first_batch_lan(seed, card):
    with socket.socket() as vacant:
        vacant.bind(("127.0.0.1", 0))
        port = str(vacant.getsockname()[1])
    with tempfile.TemporaryDirectory() as work:
        home = Path(work)
        host = Terminal(home/"host.log", "--host", "--port", port, "--code", "784135", "--seed", str(seed))
        guest = None
        try:
            host.await_text("等待玩家 B")
            guest = Terminal(home/"guest.log", "--join", "127.0.0.1", "--port", port, "--code", "784135")
            guest.await_text("B> "); host.await_text("A> ")
            host.send("heroes warrior wizard"); host.await_text("A> ")
            guest.send("heroes priest scientist"); guest.await_text("B> ")
            host.send("start"); host.await_text("摸牌：")
            host.send("done"); host.await_text("A> ")
            guest.send("done"); guest.await_text("轮到 A 出牌。")
            before = dict(HP.findall(guest.text()))
            host.send("end"); host.await_text("未执行："); host.await_text("A> ")
            host.send(f"use {card}"); host.await_text("弃牌堆 1 张"); host.await_text("A> ")
            host.send("end"); host.await_text("第 1 轮，第 2 回合")
            guest.send("view"); trace = guest.await_text("轮到 B 出牌。")
            assert "弃牌堆 1 张" in trace and dict(HP.findall(trace)) == before
            assert host.text().count("未执行：") == 1 and "未执行：" not in trace
            assert not re.search(r"[AB] 打出(?:双向)?(?:攻击|防守)[一二三]级", trace), trace
            print(f"LAN first-batch-only: seed={seed}; rejected empty end, accepted 8848 then end; B's actual client now acts")
        finally:
            if guest:
                guest.close()
            host.close()


batch_seed, batch_card = first_batch_fixture()
first_batch_local(batch_seed, batch_card)
first_batch_lan(batch_seed, batch_card)


def finish_match(seed):
    with tempfile.TemporaryDirectory() as work:
        cli = Terminal(Path(work) / "game.log", "--script", "--seed", str(seed))
        try:
            prefix = ["hp 20", "heroes warrior wizard", "heroes priest scientist", "start"]
            actions=[]
            for _ in range(90):
                deadline = time.monotonic() + 6
                frame = ""
                seat = ""
                while time.monotonic() < deadline:
                    t=cli.text()
                    m=re.search(r"(?:^|\n)([AB])> ",t[cli.pos:])
                    if m:
                        frame=t[cli.pos:cli.pos+m.start()]
                        seat=m[1]
                        cli.pos+=m.end()
                        break
                    if cli.p.poll() is not None:
                        if "结果：" in t:
                            assert len([a for a in actions if a.startswith("final ")])>=2, actions
                            outcome = re.findall(r"^结果：(.+)$",t,re.M)[-1]
                            return actions,outcome
                        raise AssertionError(t[-3000:])
                    time.sleep(.025)
                if not frame:
                    raise AssertionError(cli.text()[-3000:])
                assert "未执行：" not in frame,frame
                if prefix:
                    cmd=prefix.pop(0)
                elif "摸牌：" in frame:
                    tray = OWN.findall(frame)
                    unusable = re.search(r"#(\d+) 偷子", tray[-1]) if tray else None
                    cmd=f"done {unusable[1]}" if unusable else "done"
                elif "轮末整理。" in frame:
                    cmd="done"
                elif "请输入 guess" in frame:
                    cmd="guess 1"
                elif "choose 序号" in frame:
                    cmd="choose 1"
                elif "请用 vote draw" in frame:
                    cmd="vote draw"
                elif "轮到 " in frame:
                    cards=re.findall(r"#(\d+) ([^；\n]+)",OWN.findall(frame)[-1])
                    def pick(p):return next((i for i,n in cards if p(n)),None)
                    attack=pick(lambda s:"攻击" in s)
                    defense=pick(lambda s:s.startswith("防守"))
                    gem=pick(lambda s:s in ("8848","两败俱伤","灵珠","魔丸"))
                    if attack or defense:cmd=f"final {attack or defense}"
                    elif gem:cmd=f"use {gem} single" if dict(cards)[gem]=="魔丸" else f"use {gem}"
                    elif (half:=pick(lambda s:s=="效果半倍")) and "本回合已使用一张效果牌" not in frame:
                        cmd=f"use {half}"
                    elif (skill:=pick(lambda s:s in ("1技能牌","2技能牌","3技能牌"))):
                        n=int(dict(cards)[skill][0])
                        slot = (2 if n!=2 else 1) if seat=="A" else (2 if n==1 else 1)
                        # Each seat sacrifices slot 1 at most once if no cards remain.
                        alive=re.search(r"\[1\](?:战士|牧师)（已离场）",frame.split("你的手牌")[0].split("  英雄：")[1]) is None
                        if not alive: slot=2
                        cmd=f"skill {skill} {slot}"
                    elif (copy:=pick(lambda s:s=="分身")) and (target:=pick(lambda s:s not in ("分身","灵珠","魔丸"))):
                        cmd=f"use {copy} {target}"
                    elif (throw:=pick(lambda s:s in ("顺手牵羊","变身茄子","高ping战神","效果二倍"))):cmd=f"discard {throw}"
                    elif re.search(r"HP -?\d+",frame) and "（已离场）" not in frame.split("你的手牌")[0].split("  英雄：")[1]:
                        cmd="sacrifice 1"
                    else:raise AssertionError(frame)
                elif "combo yes" in frame:cmd="combo no"
                elif "魔丸：用" in frame:cmd="magicdone"
                else:raise AssertionError(frame)
                cli.send(cmd);actions.append(cmd)
            raise AssertionError("match took more than 90 actions")
        finally:
            cli.close()


complete=0
for seed in range(1,16):
    try:
        moves,outcome=finish_match(seed)
    except AssertionError:
        continue
    print(f"local full match: seed={seed}; {' / '.join(moves)}; {outcome}")
    complete+=1
    if complete==2:
        break
assert complete==2, "did not complete two matches through the standard executable"
