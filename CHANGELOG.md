# Changelog / 更新日志

## v1.0.0 — 2026-12-06

First public release. Supports Steam build `27180956`.

### Added
- Gold: read, add, set (CLI) with read-back verification.
- Orb charge: read and refill to 7.
- Predict next strike, optional auto-predict, and 25/50/75/100 % ruin & damage reduction.
- **English / 中文 UI switch** (top-right, English by default). CLI accepts `--lang zh|en`.
- App icon (`icon.svg`, embedded in the EXE as `icon.ico`).
- Self-contained x64 `Trainer.exe` with the prophecy helper embedded.

### UI improvements
- Hover feedback on all buttons.
- Tab order now follows the visual layout (language → predict → auto → amount → add → refresh → refill → reduction).
- "Add gold" button and amount box resized so English labels are never clipped; long status text ends with an ellipsis instead of overflowing.
- "Reduce ruin & damage" selector moved under its label with full width.
- Button accessible names match the visible captions and follow the selected language.
- Write-success status keeps its before → after values when switching language.

### 新增
- 金币读取、增加、设置（命令行），写入后回读校验。
- 水晶球充能读取与补满。
- 预言下一锤、自动预言、25/50/75/100% 降低毁坏与损伤。
- **中英文界面切换**（右上角，默认英文）；命令行支持 `--lang zh|en`。
- 应用图标（`icon.svg`，以 `icon.ico` 嵌入 EXE）。
- 内含预言组件的独立 x64 `Trainer.exe`。

### 界面优化
- 所有按钮增加悬停反馈。
- Tab 顺序与视觉布局一致。
- 加宽「加金币」按钮并缩短输入框，英文不再被截断；过长状态文字以省略号结尾。
- 「降低毁坏与损伤」下拉框移到标签下方并加宽。
- 按钮的无障碍名称与可见文字一致，并随语言切换。
- 切换语言时保留写入成功的前后数值。
