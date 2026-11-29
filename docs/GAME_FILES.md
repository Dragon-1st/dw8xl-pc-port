# 游戏文件 / Game files

本项目**不提供**游戏文件，也不提供获取、解密或分享游戏文件的方法或工具。请只使用你自己购买并从自己主机导出的游戏。

运行时需要一个**已解密**的游戏目录，结构如下：

~~~
<游戏目录>/
  eboot.bin            已解密的 ELF（文件头为 7F 45 4C 46，而不是加密的 SELF）
  sce_sys/param.sfo
  sce_module/          游戏自带的模块（libc.prx、libSceFios2.prx 等）
  LINKDATA*.BIN/IDX, movie/, bgm_*/ ...
~~~

- 在启动器中选择这个目录即可；开发时也可以放在 `dump/base/`（`dump/` 已被 `.gitignore` 忽略）。
- 已测试版本：港版中文 `CUSA00159`，本体 1.00。其他版本会显示「未测试的版本」，可能无法运行。
- 存档、着色器缓存和设置都在数据目录（打包版为 `UserData/`），不会写入游戏目录。

## 不要提交到仓库的内容

`.gitignore` 已排除 `dump/`、`out/`、`user/`、`build/`、`dist/`、`*.pkg`、`*.bin`、`*.prx`、`*.sfo` 等。
提交或发布前请再检查一遍，确保其中没有游戏文件、存档、截图、抓帧、着色器缓存或由游戏生成的报告
（例如 `out/analysis.json`）。
