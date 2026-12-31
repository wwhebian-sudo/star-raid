<!-- en-overview-added -->
> **English Overview** · *Full Chinese documentation is preserved below.*

# star-raid

480×480 vertical shoot-'em-up (shmup) game firmware for **M5Stack CoreP4X (ESP32-P4)**.

- **Hardware / Platform**: M5Stack CoreP4X (ESP32-P4)
- **Author**: [Hebian (`wwhebian-sudo`)](https://github.com/wwhebian-sudo)

---

# STAR RAID · 星海突袭

一个完整的竖版飞行射击游戏，跑在 **ESP32-P4** 掌上设备上。

480×480 像素、持续 60 FPS 软渲染。没有游戏引擎，没有一张素材图、没有一个音频文件——战机、敌机、Boss、星云、爆炸、字体，全部由代码实时画出来、算出来。

![标题画面](docs/screenshots/01-title.png)

## 硬件

| 项目 | 配置 |
| --- | --- |
| 主控 | ESP32-P4，双核 400 MHz，PSRAM 200 MHz（HEX 模式） |
| Flash | 16 MB，DIO / 80 MHz |
| 屏幕 | 480×480 MIPI-DSI，ST7102 驱动 |
| 触摸 | CST3xx 电容触摸，I2C：SDA=GPIO11，SCL=GPIO9 |
| IO 扩展 | M5IOE1（屏复位、背光、电源使能、功放使能） |
| 电源管理 | M5PM1 @ 0x6E |
| 音频 | ES8311 + I2S 标准模式，16 kHz，MCLK=2 / BCLK=6 / WS=4 / DOUT=3 |
| 参考机型 | M5Stack CoreP4X |

> 屏幕驱动、触摸驱动、IO 扩展与 PMIC 四套驱动已随仓库提供（见 `components/`），clone 即可离线编译。

## 玩法

标题画面点一下开始。

| 操作 | 效果 |
| --- | --- |
| 按住屏幕拖动 | 机体跟随手指移动，机体始终悬在手指上方，不被手指遮挡 |
| —— | 全程自动开火，不需要按键 |
| 点右下角圆形按钮 | 放炸弹，清屏并对 Boss 造成大伤害 |

- **武器靠捡**：击破敌机掉落的道具决定武器种类与等级，不需要手动切换。
- **六种主武器 × 8 级**：机炮 / 激光 / 等离子 / 散射 / 追踪 / 电弧。等级越高弹道越宽、特效越重。
- **两种副武器 × 4 级**：直射导弹 / 追踪导弹，与主武器独立成长。
- **炸弹**、**勋章**（每 22 杀必掉，非随机）、**隐藏仙子**。
- **四型敌机**：直冲机、绕行机、炮台（必掉武器，20% 掉炸弹）、重型机。
- **多阶段 Boss「赤霄」无畏舰**：登场先清场，舰首朝下、尾部三喷口，带弹幕阶段变化。
- **无固定终点**：击破 Boss 或撑满一段时间即推进下一段，四套星域背景循环，难度持续爬升。

更多的画面：

![战斗画面](docs/screenshots/02.png)
![弹幕](docs/screenshots/03.png)
![Boss 战](docs/screenshots/04.png)
![武器升级](docs/screenshots/05.png)
![星域](docs/screenshots/06.png)

## 编译与烧录

需要 **ESP-IDF v6.1**（`main/idf_component.yml` 声明 `idf: ">=6.0"`）。

```bash
# 1. 进入 ESP-IDF 环境（Windows 用开始菜单里的 "ESP-IDF PowerShell"）
cd star-raid

# 2. 设定目标芯片
idf.py set-target esp32p4

# 3. 编译（首次编译需联网，自动拉取 esp_lcd_touch 等组件）
idf.py build

# 4. 烧录并打开串口日志（COM3 换成你实际的串口号）
idf.py -p COM3 flash monitor
```

编译配置来自 `sdkconfig.defaults`（含 PSRAM、16 MB Flash、自定义分区表、400 MHz 主频等）。`sdkconfig` 是生成物，已加入 `.gitignore`，无需提交。

只想玩、不想编译的，可以用 esptool 把 Releases 里的 `*-full.bin` 整片烧到 0x0 地址：

```bash
esptool.py -p COM3 -b 921600 write_flash 0x0 STAR-RAID-full.bin
```

## 目录结构

```
star-raid/
├── main/
│   ├── main.cpp          # 入口：NVS → 板级 → 图形 → 音频 → 主循环
│   ├── wave.cpp          # 游戏本体：全部玩法、渲染、状态机（约 3000 行）
│   ├── gfx.cpp / gfx.h   # 条带渲染器，draw_bitmap 推屏
│   ├── font.cpp / .h     # 手写点阵字体
│   ├── audio.cpp / .h    # ES8311 + I2S 实时软件混音器
│   └── board.cpp / .h    # 板级初始化：I2C、IO 扩展、屏、触摸
├── components/           # 四套外设驱动（来源与许可见下表）
├── docs/screenshots/     # 截图
├── partitions.csv        # nvs 0x6000 @0xa000, factory 0x300000 @0x10000
└── sdkconfig.defaults
```

## 技术实现

**渲染**：没有整屏 framebuffer。`gfx` 分配一条**放在内部 SRAM 里的条带缓冲**——宽 480 × 高 240 × 2 字节 ≈ 230 KB，一屏分 2 段绘制、`esp_lcd_panel_draw_bitmap` 分 2 次推给 DSI，比整屏推送省一半 DMA 启动开销。像素随机读写不进 PSRAM，避开 PSRAM 带宽瓶颈；粒子、敌机表、星云这些大块数据才放 PSRAM。

**图形**：全部程序化生成。星云是向 PSRAM 里累积上万颗星点后做模糊；战机、Boss、爆炸碎片都是运行时按坐标多边形/圆/线段填充出来的，所以整个仓库没有一个图片资源。

**音频**：`audio.cpp` 是一个跑在 I2S 上的实时软件混音器，16 kHz 单声道。音效（射击、爆炸、拾取、Boss 警报）与背景琶音都是当场合成波形，不是播放音频文件。

**帧率自适应**：主循环取 `esp_timer` 的帧间 dt，换算成 `s_dt60`（相对 60 FPS 的倍率），机体的跟手系数、粒子速度、动画步进都乘这个系数，掉帧时手感不变、不会出现"慢动作"。

## 移植到别的板子

只改两处：

1. `main/board.cpp` —— 换屏驱动、触摸驱动、IO 扩展引脚、I2C 引脚。
2. `main/wave.cpp` 开头的 `W` / `H` 与 `gfx.h` 的 `SCREEN_W` —— 改分辨率。布局常量（炸弹按钮圆心、HUD 位置）按需调整。

不用 IO 扩展和 PMIC 的板子，可以直接删掉 `components/M5IOE1`、`components/M5PM1`，并在 `board.cpp` 里改成直接拉 GPIO。

## 已知限制

- 分辨率、触摸坐标、UI 布局都是按 480×480 写死的，换屏需要手工调常量。
- 关卡无限推进，没有通关结局。
- 无存档，重启从第一段星域开始。

## 第三方组件

| 组件 | 来源 | 许可 |
| --- | --- | --- |
| `esp_lcd_st7102` | [espressif/esp-iot-solution](https://github.com/espressif/esp-iot-solution)（components/display/lcd/esp_lcd_st7102） | Apache-2.0（见 `license.txt`） |
| `esp_lcd_touch_cst3xx` | CST3xx 触摸驱动，含 CST3530 固件升级子模块 | Apache-2.0（见 `license.txt`） |
| `M5IOE1` | [m5stack/M5IOE1](https://github.com/m5stack/M5IOE1) | MIT |
| `M5PM1` | [m5stack/M5PM1](https://github.com/m5stack/M5PM1) | MIT |
| `esp_lcd_touch` | [espressif/esp-bsp](https://components.espressif.com/) | Apache-2.0，构建时由组件管理器拉取 |

这几套驱动均为原样引入，未做修改；版权归各自作者所有。

## 许可

本项目代码以 **MIT** 许可发布，见 [LICENSE](LICENSE)。

游戏玩法与画面均为原创，未使用任何商业游戏的素材、名称或美术资源。
