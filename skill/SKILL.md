---
name: wechat-assistant
description: 微信Qt5聊天窗口综合助手：读消息+回消息。触屏滑动+截图+分级OCR（MineralU文字/豆包Vision图片）+SendInput中文输入
---

# WeChat Assistant — 微信 Qt5 综合助手 Skill

> 适用：main bot（贾维斯）| 平台：Windows（WSL2 OpenClaw → touch-cli + SendInput + cua-driver）
> 验证时间：2026-06-16 | 合并时间：2026-06-18

## 问题

微信 PC 版基于 **Qt5 框架**（窗口类 `Qt51514QWindowIcon`），自绘控件。以下通道全部无效：
- `cua-driver scroll`（PostMessage WM_VSCROLL）→ ❌
- `SendInput mouse_event` 滚轮 → ❌
- `cua-driver press_key` 方向键 → ❌
- `cua-driver type_text` / `hotkey` 选中复制 → ❌
- `get_window_state(som)` 截图 → ❌ 黑/空
- UIA 树 → ❌ 只有 Window > Pane 两层
- `bring_to_front` → ❌ 把窗口弄乱难恢复
- `SetWindowPos` / `MoveWindow`（跨进程）→ ❌ Windows 阻止

## 当前可用通道

| 通道 | 用途 | 说明 |
|------|------|------|
| ✅ **touch-cli swipe** | 滚动聊天内容 | InjectTouchInput 触屏注入，唯一可用的滚动方式 |
| ✅ **PowerShell CopyFromScreen** | 截图 | 桌面区域截图，支持屏幕外窗口 |
| ✅ **SetCursorPos + mouse_event** | 点击 | 真实鼠标事件，Qt5 自绘控件响应 |
| ✅ **keybd_event** | 快捷键 | Ctrl+A/V/↓/回车 有效 |
| ✅ **SendInput(Unicode)** | 中文输入 | KEYEVENTF_UNICODE 逐字输入 |

---

## 触发条件

| 操作 | 触发词 |
|------|--------|
| **读消息** | "看看微信消息" "看看XX聊了什么" "读取微信聊天" "把微信记录提取出来" |
| **回复** | "回复微信" "豆包回微信" "给XX回一下" "帮我回个微信" |

## 核心流程

### 通用步骤

无论读还是回，先确认窗口状态：

```
1. cua-driver__list_windows() → 获取 Weixin.exe pid
2. 确认聊天子窗口存活（title 含"聊天记录"/联系人名称）
3. 如窗口最小化：ShowWindow(hwnd, 3) 最大化
4. 准备 WSL2 终端：ShowWindow(wsl_hwnd, 6) 最小化（避免挡视野）
```

**窗口控制统一用 ShowWindow（标题栏不响应 click/tap）：**
| 操作 | ShowWindow 码 | 尺寸 |
|------|:---:|------|
| 还原 | 1 或 9 | 1100×801 |
| 最大化 | 3 | 1573×1005@(-7,-7) |
| 最小化 | 6 | 隐藏到任务栏 |

---

### 流程 A：读取微信聊天记录

#### Step A1：触屏滑动到目标位置

```bash
TOUCH_CLI="<workspace>/touch-cli/touch-cli.exe"
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe \
  -Command "& '$TOUCH_CLI' swipe <x1> <y1> <x2> <y2> <ms>"
```

**方向铁律：**
- ❌ `y1 > y2`（手指向上滑）= 看最新消息
- ✅ `y1 < y2`（手指向下滑）= 看更早历史

**参数建议：**
- 慢滑：y 差 50-100px，ms 800-1000
- 快滑：y 差 200-400px，ms 500-800
- x 选 300-800（聊天内容区域）

#### Step A2：截图

```python
import subprocess, shutil, os
# 写独立 .ps1 文件（防止覆盖）
ps_code = '''
Add-Type -AssemblyName System.Drawing
$bounds = [System.Drawing.Rectangle]::FromLTRB(0, 0, 1560, 1040)
$bmp = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
$graphics = [System.Drawing.Graphics]::FromImage($bmp)
$graphics.CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty, $bounds.Size)
$bmp.Save("$env:TEMP\\\\wechat_read.png")
$graphics.Dispose(); $bmp.Dispose()
'''
with open('/tmp/ps_read.ps1', 'w') as f: f.write(ps_code)
subprocess.run(['/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe',
    '-ExecutionPolicy','Bypass','-File','/tmp/ps_read.ps1'], capture_output=True, timeout=15)
shutil.copy2('%TEMP%\wechat_read.png', './wechat_read.png')
```

#### Step A3：分级 OCR（视觉优化策略）

**核心原则：省 Token 优先**

```
优先 → MinerU OCR（纯文字提取，0 token 成本）
  ↓ 图片/表情包/小程序 → 豆包 Vision API 解析
  ↓ 多张图片 → 批量视觉分析
```

**A3a：MinerU OCR（文字消息，默认路径）**
```bash
python3 ~/.openclaw/skills/mineru-skill/scripts/mineru.py wechat_read.png --stdout
```
- 文字消息 → 正常提取发送者和内容
- 图片消息 → 输出 `<!-- image-->` 标记
- 语音消息 → 输出时长+发送者

**A3b：豆包 Vision 解析图片内容**（当 MinerU 返回大量 `image` 标记时启用）
```python
import base64, json, requests
with open('wechat_read.png', 'rb') as f:
    b64 = base64.b64encode(f.read()).decode()
# 压缩到 780px 宽 JPEG quality=70
resp = requests.post(
    'https://ark.cn-beijing.volces.com/api/v3/chat/completions',
    headers={'Authorization': 'Bearer <ark_api_key>', 'Content-Type': 'application/json'},
    json={
        'model': 'doubao-seed-1-6-vision-250815',
        'messages': [{
            'role': 'user',
            'content': [
                {'type': 'image_url', 'image_url': {'url': f'data:image/png;base64,{b64}'}},
                {'type': 'text', 'text': '请识别这张微信聊天截图中所有可见的文字内容，包括联系人名称、消息文本。如看到图片表情包，描述其内容。'}
            ]
        }]
    }, timeout=30
)
result = resp.json()['choices'][0]['message']['content']
```

**A3c：批量多图分析**（连续滚动截取的 5-10 屏）
- 用 `sessions_spawn` 开子代理并行跑视觉分析
- 每子代理处理 2-3 张截图
- 汇总后返回完整聊天记录

#### Step A4：循环采集

```
loop:
  1. touch-cli swipe（步长 50-100px，间隔 1-2s 让微信渲染）
  2. sleep 1
  3. CopyFromScreen 截图
  4. 复制到 WSL2
  5. MinerU OCR（快速模式）
  6. 内容有变化 → 继续；无变化 → 停止
  7. 如需要看图片 → 豆包 Vision 解析
```

#### Step A5：整理输出

格式：
```
📱 [联系人/群名]

[时间] [发送者]: [消息内容]
[时间] [发送者]: [消息内容]
┄ 图片: [豆包描述]
```

---

### 流程 B：回复微信（起草+发送）

#### Step B1：截图微信当前状态
```bash
pythonw.exe "%USERPROFILE%\Desktop\_cap_now.py"
```
输出：`%USERPROFILE%\Desktop\_wechat_now.png`

#### Step B2：豆包 Vision 分析上下文 + 生成草稿

```python
# 同 Step A3b 的 Vision 调用
# prompt 改为：
text = '这是微信聊天界面截图。请识别：1) 最后一个聊天对象是谁 2) 对方最新消息是什么 3) 输入框是否有已有文字。生成一个 10-30 字的回复草稿，口语化、自然。如果是群聊，注意准确的@对象。'
```

#### Step B3：定位输入框并输入中文

方式一：搜索联系人（如需要切换聊天对象）
```powershell
# click 搜索框 (143, 93) → SendInput 输入名称
SetCursorPos 143 93
mouse_event 0x2; mouse_event 0x4  # down+up

# keybd_event 逐键输入名称（SendInput Unicode 也行）
SendInput %KEYEVENTF_UNICODE% %CHINESE_CHARS%

# ↓ 键选中结果 → 回车进入聊天
keybd_event VK_DOWN 0 0 0; keybd_event VK_DOWN 0 KEYEVENTF_KEYUP 0
keybd_event VK_RETURN 0 0 0; keybd_event VK_RETURN 0 KEYEVENTF_KEYUP 0
```

方式二：直接输入（已在正确聊天窗口）
```powershell
# 点击输入框中央 (779, 918)
SetCursorPos 779 918
mouse_event 0x2; mouse_event 0x4

# Ctrl+A 清空旧文字
keybd_event VK_CONTROL 0 0 0
keybd_event 0x41 0 0 0; keybd_event 0x41 0 KEYEVENTF_KEYUP 0
keybd_event VK_CONTROL 0 KEYEVENTF_KEYUP 0

# SendInput Unicode 逐字输入草稿
# 每个字符：
# keybd_event 0 0 KEYEVENTF_UNICODE 0; 插入字符
# keybd_event 0 0 KEYEVENTF_UNICODE | KEYEVENTF_KEYUP 0

# ⚠️ 不点发送、不按回车，留给用户确认
```

#### Step B4：操作完成后还原窗口
```powershell
ShowWindow(wsl_hwnd, 9)  # 还原 WSL2 终端
```

---

## 微信界面 UI 地图

> 窗口最大化 `ShowWindow(hwnd, 3)` → 1573×1005，原始位置 (-7,-7)
> 所有坐标均为**屏幕绝对坐标**，DPI 150%

**参考文档**：`wiki/syntheses/wechat-ui-map.md`

### 关键坐标速查

| 元素 | 屏幕坐标 | 用途 |
|------|---------|------|
| 搜索框 | (143, 93) | 点击后输入联系人名称搜索 |
| 输入框中央 | (779, 918) | 点击定位输入焦点 |
| 发送按钮 | (1486, 918) | Send，但不自动点 |
| 表情 | (293, 868) | 表情按钮 |
| 文件 | (333, 868) | 文件发送按钮 |
| 截图 | (373, 868) | 截图按钮 |

### 联系人列表

| 序号 | 屏幕坐标 | 说明 |
|:---:|---------|------|
| 0 | (113, 158) | 第1个联系人 |
| 1 | (113, 218) | 第2个 |
| 2 | (113, 278) | 第3个 |
| 3 | (113, 338) | 第4个 |
| 4 | (113, 398) | 第5个 |
| 5 | (113, 458) | 第6个 |

### 聊天区域
- **标题栏**：(779, 93) — 当前聊天对象名称
- **消息区域**：y≈110 到输入框上方
- **列表右边界**：(247, —) 屏幕绝对 x≈247

---

## Qt5 微信铁律

- ❌ **PostMessage 完全无效**：type_text、hotkey、scroll 全部不响应
- ❌ **cua-driver bring_to_front** 失效（exit_code=1）
- ❌ **标题栏 button tap/click** 不响应
- ❌ **get_window_state(som)** 黑屏/空
- ❌ **UIA element_index** 无子元素可用
- ✅ **SetCursorPos + mouse_event** 点击有效
- ✅ **keybd_event** 快捷键有效（Ctrl+A/V/↓/回车）
- ✅ **SendInput(Unicode)** 中文输入有效
- ✅ **ShowWindow(hwnd, 3/1/6)** 窗口控制有效
- ✅ **touch-cli swipe** 触屏滚动有效

## 已有辅助脚本（Windows Desktop，%USERPROFILE%\Desktop\）

| 脚本 | 用途 |
|------|------|
| `_cap_now.py` | GDI BitBlt 截图微信窗口 → `_wechat_now.png` |
| `_max_wx.py` | 最大化/还原微信窗口 |
| `_toggle_wx.py` | ShowWindow(1)↔ShowWindow(3) 切换 |
| `_search_ft.py` | 搜索框输入"文件传输助手"→↓→回车 |
| `_type_ft.py` | SendInput 中文测试消息 |
| `_type_bottom.py` | 点击输入框+Ctrl+A清空+中文输入 |
| `_min_wsl.py` | 最小化 WSL2 终端 |
| `_probe_max.py` | 探测右上角按钮坐标 |
| `_map_ui.py` | 完整 UI 测绘 |
| `_wx_ui_map.json` | 18 个 UI 元素坐标数据库 |

## 注意事项

1. **触屏滑动方向先确认** — 手指向上滑=看最新消息（不要搞反）
2. **小步慢滑** — 每次 y 差 50-100px，微信渲染慢
3. **每步间隔 1-2s** — 等微信渲染完再截图
4. **不要 bring_to_front** — 会把窗口弄飞
5. **主窗口在屏幕外不影响子窗口内容渲染**
6. **每个 PowerShell 脚本独立写 .ps1 文件** — 避免被后续命令覆盖
7. **不自动发送** — 草稿输入完留用户确认
8. **省 Token** — 默认走 MinerU OCR，只有遇图片才抬 Vision

## 相关参考

- UI 坐标地图：`wiki/syntheses/wechat-ui-map.md`
- Touch-CLI Skill：`skills/touch-cli/SKILL.md`
- MinerU-Skill：`~/.openclaw/skills/mineru-skill/SKILL.md`
