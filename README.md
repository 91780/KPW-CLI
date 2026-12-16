# 卡牌王 CLI

双人卡牌游戏。这个命令行版按 KPW v1.2 和作者补充的细则实现。联机时双方请使用同一版本的程序。

## Windows 开玩

解压后运行 **KPW-CLI.exe**。无需安装 Node.js。

- **同机轮流**：在首页输入 `1`。每次换玩家，交给另一人，再按一次回车显示自己的牌。
- **同机双开**：房主输入 `2`。第二个窗口输入 `3`，地址填 `127.0.0.1`，再输入六位房间码。默认只允许本机连接。
- **两台电脑**：房主输入 `4`，填写本机的局域网 IPv4；另一位输入 `3`，填写相同 IPv4 和六位房间码。默认 TCP 39901。只在受信局域网内使用，不要把该端口转发到公网。
- 也可在终端运行 `KPW-CLI.exe --host` 或 `KPW-CLI.exe --join 127.0.0.1 --code 123456`，把示例房间码换成自己的。跨设备开房时可用 `--host --bind 本机局域网IPv4`。需要防火墙许可时只勾选私人网络。

输入 `heroes warrior wizard` 选战士和巫师，或输入 `heroes priest scientist` 选牧师和科学家；两组各选一名。A 在双方选好后输入 `start`。双方摸牌后分别输入 `done`。卡牌名前的数字是指令使用的牌号，不是等级。比如你持有 `#12 攻击二级`，轮到你时输入 `final 12`。可以输入 `help` 或直接回车查看当前阶段。联机终端每秒检查房间变化；输入中的指令不会因刷新丢失。

终端里可以直接按方向键选牌。↑↓ 移动，←→ 切换手牌、保护牌和英雄，空格选中或取消。选到技能牌后，在英雄栏按空格指定使用它的英雄。选好后按回车预览；预览把你和对手的伤害、抵御与回复分开显示。再按一次回车，就提交刚才预览的同一组牌；按 Esc 可以取消。两人血量旁的「← 当前出牌」标明现在轮到谁。

开局时也可以按方向键，在两组选人中各选一名英雄，再按回车。出牌时，选中一张可以单独使用的牌，可按 U 使用；需要另选目标或支付费用的动作仍可以用文字指令。文字指令保留不变，输入 `preview` 后也可以直接按回车确认。

| 指令 | 用法 |
| --- | --- |
| `preview 12` | 核对最终出牌及预计结算，不消耗牌 |
| `final 12` | 提交编号12的攻击牌或防守牌作为第二批出牌 |
| `end` | 本回合已经实际打出过牌时，可以不出第二批而直接结束回合 |
| `final 12 65:1` | 提交编号12的牌，另用编号65的技能牌，并指定英雄1 |
| `use 43` | 在最终出牌前单独用编号43的牌，牌有目标时照界面补参数 |
| `skill 70 2` | 独立打出编号70的技能牌，指定英雄2 |
| `drawmove 19` / `move 19` | 摸牌时／其他允许时，在手牌和保护位之间移动编号19的牌 |
| `exchange 12 13 / 18 19` | 两边整组互换，斜杠前是放进保护位、后是取回 |
| `discard 43` | 摸牌时任选弃一张，或出牌时丢弃牌面允许自由丢弃的牌 |
| `sacrifice 2` | 条件满足时献祭英雄2 |
| `surrender` / `quit` | 前者投降，后者退出程序或离开房间 |

局域网服务只允许两名玩家，通过六位房间码加入。协议没有加密，不应用于不受信的网络。

## 从源码构建

Windows 推荐 Visual Studio 2022 的 C++ 桌面开发工具和 CMake 3.20 以上：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --verbose
.\build\Release\KPW-CLI.exe
```

Linux 或其他使用 CMake 的构建环境：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
./build/KPW-CLI
```

测试包括规则场景，以及从实际可执行文件运行的同机、两客户端环回对局。后一项需要 Python 3.8 或更新版本；仅需编译程序时可用 `-DBUILD_TESTING=OFF`。GitHub Actions 使用 MSVC 构建和运行这些测试，再打包 Windows x64 ZIP。

详见 [许可证与归属](LICENSES.md)。
