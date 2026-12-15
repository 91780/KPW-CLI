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
        host.send(f"final {a}")
        host.await_text("轮到 B 出牌。")
        guest.send("view")
        guest.await_text(f"B：HP {after_hit}/")
        guest.send(f"final {b}")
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
