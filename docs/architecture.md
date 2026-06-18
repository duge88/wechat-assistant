# 架构说明

## 问题：Qt5 自绘控件的"黑盒"

微信 PC 版（Weixin.exe）基于 Qt5 框架，窗口类 `Qt51514QWindowIcon`。Qt5 使用自绘控件（custom-drawn widgets），不走标准 Windows 控件管道。

这意味着：
- **UIA 树**只有 Window > Pane 两层，element_count = 0
- **PostMessage** 发送的键盘/鼠标事件被 Qt5 的事件循环过滤
- **GetWindowDC / BitBlt** 截屏可工作（窗口内容绘制在自己 HDC 上）
- **CopyFromScreen** 截屏可工作（桌面合成层）
- **SendInput** 键盘事件可通过 KEYEVENTF_UNICODE 输入文本
- **InjectTouchInput** 触屏事件可滚动内容（Qt5 实现了 WM_TOUCH 处理）
- **ShowWindow** 窗口状态控制不受 Qt5 影响

## 数据流

### 读取数据流

```
                    ┌─────────────────┐
                    │  InjectTouchInput │
                    │  (touch-cli swipe)│
                    └────────┬────────┘
                             │ 滚动聊天内容
                             ▼
                    ┌─────────────────┐
                    │ CopyFromScreen   │
                    │ (PowerShell)     │
                    └────────┬────────┘
                             │ 截图
                             ▼
                    ┌─────────────────┐
                    │   MinerU OCR     │ ← 文字消息（免费）
                    │   /              │
                    │  豆包 Vision     │ ← 图片/表情（按需）
                    └────────┬────────┘
                             │ 文本输出
                             ▼
                    ┌─────────────────┐
                    │  结构化聊天记录   │
                    └─────────────────┘
```

### 回复数据流

```
                    ┌─────────────────┐
                    │  GDI BitBlt     │
                    │  截图当前界面    │
                    └────────┬────────┘
                             │
                             ▼
                    ┌─────────────────┐
                    │  豆包 Vision    │
                    │  分析上下文     │
                    └────────┬────────┘
                             │ 文本草稿
                             ▼
                    ┌─────────────────┐
                    │ SendInput(Unicode)│
                    │  输入回复内容    │
                    └────────┬────────┘
                             │
                             ▼
                    ┌─────────────────┐
                    │ 用户确认 → 发送  │
                    └─────────────────┘
```

## 关键技术

### 1. Touch Injection API

Windows 8+ 引入的 `InjectTouchInput` API，可以模拟多点触控手势。

```c
InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT);
POINTER_TOUCH_INFO contact = {0};
contact.pointerInfo.pointerType = PT_TOUCH;
contact.pointerInfo.pointerFlags = POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE;
contact.pointerInfo.ptPixelLocation = {x, y};
contact.touchFlags = TOUCH_FLAG_NONE;
contact.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION;
InjectTouchInput(1, &contact);
```

**已知限制：**
- 事件只发送给当前前台窗口
- UWP 应用的 RealTimeStylus/DirectInk 通道过滤模拟触摸
- Qt5 微信的 WM_TOUCH 处理接受 InjectTouchInput 事件

### 2. SendInput Unicode

Win32 `SendInput` 配合 `KEYEVENTF_UNICODE` 标志可以直接发送 Unicode 字符：

```c
INPUT inputs[2];
// Key down
inputs[0].type = INPUT_KEYBOARD;
inputs[0].ki.wVk = 0;
inputs[0].ki.wScan = ch;  // Unicode codepoint
inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
// Key up
inputs[1].type = INPUT_KEYBOARD;
inputs[1].ki.wVk = 0;
inputs[1].ki.wScan = ch;
inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
SendInput(2, inputs, sizeof(INPUT));
```

**优势：** 绕过 Qt5 键盘过滤，直接向窗口消息队列注入 Unicode 字符。

### 3. 分级视觉处理

```
代价分析（单次）:
├── MinerU OCR:     ~0 tokens（本地处理）
├── 豆包 Vision:    ~75k-150k tokens（API 调用）
└── 全量 Vision:    ~750k+ tokens（多屏连续）

策略:
1. 默认 MinerU OCR → 文字消息直接出
2. 检测到图片/表情包 → 抬 Vision 解析
3. 批量场景 → spawn 子代理并行处理
```

## 窗口操控通道选择

| 目标 | 推荐通道 | 原因 |
|------|---------|------|
| 标题栏最小化/关闭 | UIA Invoke | Electron/Qt5 唯一有效方式 |
| 标题栏最大化/还原 | ShowWindow | 系统级，强制有效 |
| 内容区域点击 | SendInput(INPUT_MOUSE) | 跨 Qt5 自绘控件 |
| 内容区域滚动 | InjectTouchInput | Qt5 微信唯一接受的方式 |
| 文本输入 | SendInput(Unicode) | Qt5 唯一接受的键盘事件 |
| Ctrl+C/V | keybd_event | 系统级快捷键 |
