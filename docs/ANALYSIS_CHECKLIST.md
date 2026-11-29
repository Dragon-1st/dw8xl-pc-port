# 《真三国无双7：猛将传》PS4 版移植检查清单

## 第 0 步：shadPS4 基线测试
1. 确认你的《真三国无双7：猛将传》PS4 Dump 信息：
   - Title ID（例如港中/日版/美版对应不同的 `CUSAxxxxx`，可在 `sce_sys/param.sfo` 查看）
   - 补丁版本号（`VERSION` / `APP_VER`）
   - 已包含的 DLC 列表
2. 使用 **shadPS4** 运行游戏，记录所用模拟器版本及以下情况：
   - [ ] 能否正常进入标题画面？
   - [ ] 片头动画 / 过场 CG 是否正常播放（观察 `libSceAvPlayer` / `libSceVideodec` 日志）？
   - [ ] 语音与 BGM 是否正常（观察 `libSceAudioOut` / `libSceAjm` 日志）？
   - [ ] 能否正常选将并进入战场？
   - [ ] 同屏小兵数量多时渲染是否正常、有无贴图错乱或全灰？
   - [ ] 2P 本地分屏是否可用？
   - [ ] 日志中出现的所有 `Unimplemented` / `Stub` 函数列表：
     - `...`

## 第 1 步：`eboot.bin` 静态依赖分析
用 `python tools/analyze_elf.py --json dump/base/eboot.bin > build/base-analysis.json` 生成本体和补丁的 JSON 报告，并使用各自的输入指纹标识结果。

- [x] 生成当前本体和补丁的依赖与导入符号报告，输出保存在本地的 `build/` 目录。
- [ ] 结合游戏自带的 `sce_module/*.prx` 清单与运行日志，确认各依赖由哪里提供。
- [ ] 依据缺失函数日志，逐项核对参考运行时中的注册、函数行为和调用约定。源码字符串对照只提供候选项。

## 第 2 步：逆向定位关键补丁点（Ghidra / IDA）
后续做 PC 增强（高分辨率 / 高帧率 / 超宽屏）时需要定位的位置：
- [ ] 分辨率初始化（搜索 `sceVideoOut` 调用或 `1920` / `1080` 常量）
- [ ] 帧率限制 / 主循环 Sleep（搜索 `sceVideoOutGetResolutionStatus` 或微秒/毫秒等待循环）
- [ ] 相机宽高比（搜索 `16/9` 浮点常量 `0x3fe38e39` / `1.7777778`）
- [ ] 字体集选择与 UI 缩放逻辑
