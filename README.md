# WeChat Assistant — 微信桌面自动化工具集

> 让 AI 看懂微信、操作微信，无需任何 API 接入。

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Platform: Windows](https://img.shields.io/badge/Platform-Windows%2010%2F11-blue)]()

---

## 概述

微信 PC 版基于 **Qt5 框架**（窗口类 `Qt51514QWindowIcon`），自绘控件导致所有标准 Windows 自动化方案（UIA、PostMessage、SendMessage、CDP 等）全部失效。

本工具集解决了这个"Qt5 黑盒"问题，通过三通道注入技术实现微信聊天记录的**读取**和**自动回复**：

| 功能 | 说明 |
|------|------|
| 👁 **读取聊天记录** | 触屏滚动 + 截图 + 分级 OCR（MinerU 文字 / 豆包 Vision 图片） |
| ✋ **回复消息** | 截图分析上下文 → 生成草稿 → SendInput Unicode 中文输入 |
| 🪟 **窗口控制** | UIA / Touch Injection / Win32 API 三通道操控 |

---

## 目录结构

```
wechat-assistant/
├── touch-cli/             # 三通道窗口操控工具（C 源码）
│   └── touch-cli.c        #   编译：cl / gcc
├── skill/                 # OpenClaw SKILL 定义
│   └── SKILL.md           #   完整操作规范
├── scripts/               # Windows 辅助脚本
│   ├── cap_wechat.py      #   微信窗口截图（GDI BitBlt）
│   ├── send_chinese.py    #   SendInput Unicode 中文输入
│   ├── screenshot_desktop.ps1  # 桌面区域截图
│   └── clipboard_paste.ps1     # 剪贴板 + Ctrl+V 粘贴
├── docs/
│   ├── wechat-ui-map.md   # 微信界面坐标地图
│   └── architecture.md    # 架构说明
├── README.md
├── LICENSE                # MIT
└── .gitignore
```

---

## 工作原理

### Qt5 微信的"黑盒"问题

以下是经过实机验证的全部**失效通道**：

| 方案 | 结果 |
|------|:----:|
| `cua-driver scroll`（PostMessage WM_VSCROLL） | ❌ |
| `SendInput mouse_event` 滚轮 | ❌ |
| `keybd_event` 方向键上下 | ❌ |
| `type_text` / `hotkey` Ctrl+A/C/V | ❌ |
| `get_window_state(som)` 截图 | ❌ 黑屏 |
| UIA 树（element_index） | ❌ 无元素 |
| `bring_to_front`（SetForegroundWindow） | ❌ 窗口乱飞 |
| `SetWindowPos` / `MoveWindow`（跨进程） | ❌ 被阻止 |
| 标题栏 tap/click（PostMessage） | ❌ 不响应 |

### 唯一可行方案

```
[读取通道]
touch-cli swipe (触屏注入) → PowerShell CopyFromScreen → MinerU OCR / 豆包 Vision
     ↓ 只触屏注入有效           ↓ 绕过黑屏问题          ↓ 分级处理

[回复通道]
截图 → 豆包 Vision 分析 → 生成草稿 → SendInput(Unicode) 输入 → Ctrl+V 粘贴
                                     ↓                    ↓
                                  Qt5 唯一接受的       剪贴板中转
                                  文本输入方式
```

### 三通道窗口控制（touch-cli）

| 通道 | 技术 | 适用场景 |
|------|------|---------|
| 🖱 **鼠标注入** | `SendInput(INPUT_MOUSE)` | 标题栏按钮、非客户区 |
| 👆 **触屏注入** | `InjectTouchInput` | 内容区滚动（唯一微信可用的滚动方式） |
| ♿ **UIA 自动化** | `IUIAutomation::Invoke` | Electron/Chromium 标题栏按钮 |

---

## 快速开始

### 环境要求

- Windows 10/11
- 微信 PC 版（最新版）
- Python 3.8+（运行辅助脚本）
- 可选：火山方舟 API Key（豆包 Vision 用于图片识别）

### 读取聊天记录

```bash
# 1. 找到微信窗口 HWND
touch-cli.exe --locate "微信"

# 2. 触屏滑动（手指向下滑 = 看更早历史）
touch-cli.exe swipe 500 500 500 400 800

# 3. 截图
powershell -File scripts/screenshot_desktop.ps1 -Output wechat.png

# 4. OCR 提取文字（需要 MinerU）
python3 mineru.py wechat.png --stdout
```

### 发送消息

```bash
# 1. 点击输入框（鼠标注入）
touch-cli.exe click 779 918

# 2. 输入中文
python scripts/send_chinese.py "你好，消息已收到～"

# 或者用剪贴板粘贴
powershell -File scripts/clipboard_paste.ps1 -Text "你好，消息已收到～"
```

---

## OpenClaw 集成

如果你使用 [OpenClaw](https://openclaw.ai) 作为 AI 代理框架，可以直接加载 `skill/SKILL.md`：

```
Available skills 列表中会显示 wechat-assistant
触发词："看看微信消息" / "回复微信" / "读取微信聊天"
```

Skill 包含完整的操作流程：
- **流程 A**：读取聊天记录（触屏滚动 → 截图 → 分级 OCR → 循环采集）
- **流程 B**：回复微信（截图 → 视觉分析 → 草稿生成 → 中文输入）
- 视觉优化策略：默认走 MinerU OCR（零 token 成本），遇图片才抬 Vision API

---

## 辅助脚本一览

| 脚本 | 用途 | 依赖 |
|------|------|------|
| `cap_wechat.py` | 微信窗口 GDI 截图 | Python + ctypes |
| `send_chinese.py` | SendInput Unicode 中文输入 | Python + ctypes |
| `screenshot_desktop.ps1` | 桌面区域截图 | PowerShell |
| `clipboard_paste.ps1` | 剪贴板设置 + Ctrl+V 粘贴 | PowerShell |

---

## 相关项目

- [SightFlow](https://github.com/sightflow-dev/sightflow-desktop-agent) — 开源工作记忆引擎，纯视觉桌面 Agent（Apache 2.0）
- [MinerU](https://github.com/opendatalab/MinerU) — 文档/图片 OCR 工具
- [trycua/cua-driver](https://github.com/trycua/cua-driver) — 桌面操控驱动

---

## License

MIT License. See [LICENSE](LICENSE).
