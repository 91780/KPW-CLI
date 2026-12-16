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

def terminal_client(binary, seed, script):
    """Run a local game through a real PTY (Windows is covered by pipe tests)."""
    if os.name == "nt":
        return
    import errno
    import pty
    import select
    import time

    master, slave = pty.openpty()
    try:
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
    assert re.search(r"A：HP [^\r\n]+← 当前出牌", shown), shown
    assert dict(HP.findall(shown))["B"] == before_hp, shown
    assert a in dict(OWN_CARD.findall(OWN.findall(shown)[-1])), shown
    expect("A> ")
    send("\r")
    applied = handoff("B")
    assert "轮到 B 出牌。" in applied and dict(HP.findall(applied))["B"] == str(after_hit), applied
    assert re.search(r"B：HP [^\r\n]+← 当前出牌", applied), applied
    print("local PTY: arrow selection, protection and hero pages, preview, same action confirmed")


terminal_client(EXE, seed, arrow_game)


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
                elif "轮末整理，下轮先手" in frame:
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
