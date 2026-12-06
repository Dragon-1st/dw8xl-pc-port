"""The launcher's UI language: the Chinese text in the code is the key, EN its English.

LANG is chosen once at import: launcher.json "language" ('zh', 'en' or 'auto', the default);
'auto' is Chinese when the Windows UI language is Chinese, else English. DW8XL_LANG=zh/en
overrides it (for testing). A change in the launcher applies after restarting it.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import json
import os
import sys
from pathlib import Path

LANGUAGES = ('auto', 'zh', 'en')


def config_path():
    """launcher.json, found the way dw8xl_launcher.pyw finds its data folder."""
    if getattr(sys, 'frozen', False):
        default = Path(sys.executable).resolve().parent / 'UserData'
    else:
        default = Path(__file__).resolve().parent.parent
    return Path(os.environ.get('SANCTUARY_DATA_DIR') or default) / 'launcher.json'


def configured_language():
    """The launcher.json setting: 'auto', 'zh' or 'en'."""
    try:
        value = json.loads(config_path().read_text(encoding='utf-8')).get('language', 'auto')
    except (OSError, ValueError, AttributeError):
        value = 'auto'
    return value if value in LANGUAGES else 'auto'


def system_language():
    """'zh' when the Windows UI language is Chinese (primary language id 0x04), else 'en'."""
    try:
        import ctypes
        return 'zh' if ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3FF == 0x04 else 'en'
    except (AttributeError, OSError):
        return 'en'


def choose_language():
    value = os.environ.get('DW8XL_LANG', '').strip().lower() or configured_language()
    return value if value in ('zh', 'en') else system_language()


def tr(text):
    """The text in the UI language (the Chinese text itself when that is Chinese or has no entry)."""
    return EN.get(text, text) if LANG == 'en' else text


EN = {
    # ---- option lists
    '关': 'Off',
    '自动（按连接的手柄）': 'Automatic (the connected controller)',
    '按键图标': 'Button icons',
    'DLSS（NVIDIA RTX）': 'DLSS (NVIDIA RTX)',
    '官方源': 'Official servers',
    '清华 TUNA 镜像': 'Tsinghua TUNA mirror',
    '中科大 USTC 镜像': 'USTC mirror',
    '窗口': 'Windowed',
    '无边框全屏': 'Borderless fullscreen',
    '独占全屏': 'Exclusive fullscreen',
    '16:9（1920×1080）': '16:9 (1920×1080)',
    '21:9 超宽（2560×1080）': '21:9 ultrawide (2560×1080)',
    '32:9 超宽（3840×1080）': '32:9 ultrawide (3840×1080)',
    '1920×1080（原生）': '1920×1080 (native)',
    '2560×1440（实验性）': '2560×1440 (experimental)',
    '3840×2160（实验性）': '3840×2160 (experimental)',
    '默认': 'Default',
    # ---- keyboard rows (PS4 button, action)
    '□ 普通攻击': '□ Normal attack',
    '△ 蓄力攻击': '△ Charge attack',
    '○ 无双乱舞 / 确认': '○ Musou attack / Confirm',
    '✕ 跳跃 / 返回': '✕ Jump / Back',
    'L1 防御 / 视角': 'L1 Guard / Camera',
    'R1 切换武器': 'R1 Switch weapon',
    'L2 呼唤战马': 'L2 Call horse',
    'R2 切换地图': 'R2 Toggle map',
    'R3 觉醒 (Rage)': 'R3 Rage',
    'OPTIONS 信息 / 跳过': 'OPTIONS Info / Skip',
    '触摸板 暂停菜单': 'Touchpad Pause menu',
    '触摸板(右)': 'Touchpad (right)',
    '移动 前': 'Move forward',
    '移动 后': 'Move back',
    '移动 左': 'Move left',
    '移动 右': 'Move right',
    '镜头 上': 'Camera up',
    '镜头 下': 'Camera down',
    '镜头 左': 'Camera left',
    '镜头 右': 'Camera right',
    '十字键 上 (护卫指令)': 'D-pad up (bodyguard orders)',
    '十字键 下': 'D-pad down',
    '十字键 左': 'D-pad left',
    '十字键 右': 'D-pad right',
    # ---- controller rows and pad buttons
    '○ 无双 / 确认': '○ Musou / Confirm',
    'L1 防御': 'L1 Guard',
    'R3 觉醒': 'R3 Rage',
    '按下左摇杆 LS': 'Left stick press LS',
    '按下右摇杆 RS': 'Right stick press RS',
    '触摸板': 'Touchpad',
    '（不使用）': '(unused)',
    # ---- game folder and update checks
    '该文件夹里没有 eboot.bin': 'this folder has no eboot.bin',
    '该文件夹里没有 sce_sys/param.sfo': 'this folder has no sce_sys/param.sfo',
    '找不到这个文件夹。': 'Folder not found.',
    '补丁在子文件夹「{name}」里，请选到那一层。':
        'The update is in the subfolder "{name}"; choose that folder instead.',
    '这里没有 eboot.bin。请选补丁解包后的那一层文件夹（里面有 eboot.bin 和 sce_sys）。':
        'No eboot.bin here. Choose the folder of the unpacked update (the one with eboot.bin and sce_sys).',
    '这里没有 sce_sys/param.sfo，补丁可能没有完整解包。':
        'No sce_sys/param.sfo here; the update may not be fully unpacked.',
    '这是游戏本体（{title_id} {version}），不是更新补丁。本体请填在上面的「游戏目录」。':
        'This is the base game ({title_id} {version}), not an update. Put the base game in "Game folder" above.',
    '补丁目录不能和游戏目录相同或互相包含，请把补丁解包到单独的文件夹。':
        'The update folder cannot be the game folder or be inside it (or contain it). '
        'Unpack the update to a separate folder.',
    '这个补丁属于 {title_id}，和游戏目录的 {game_id} 不是同一个版本的游戏。':
        'This update is for {title_id}, but the game folder holds {game_id}: not the same version of the game.',
    '已识别：{title_id} 更新补丁 v{version}': 'Found: {title_id} update v{version}',
    # ---- main window
    '游戏': 'Game',
    '显示与画质': 'Display',
    '键盘键位': 'Keyboard',
    '手柄': 'Controller',
    '编译运行时': 'Build runtime',
    '高级': 'Advanced',
    '就绪': 'Ready',
    '保存设置': 'Save settings',
    '▶ 开始游戏': '▶ Play',
    # ---- Game page
    '游戏目录（已解包的游戏，含 eboot.bin）': 'Game folder (the unpacked game, with eboot.bin)',
    '浏览…': 'Browse…',
    '更新补丁目录（可选）': 'Update folder (optional)',
    'DLC 文件夹（可选）': 'DLC folder (optional)',
    'DLC 必须是已经解包的文件夹（加密的 PKG 不能直接用）。':
        'DLC must be unpacked folders (an encrypted PKG cannot be used directly).',
    '未设置：按游戏目录旁的 addcont 自动查找。有 DLC 时，点「浏览…」选择 addcont 文件夹，'
    '或其中 {title_id} 那一级。':
        'Not set: addcont beside the game folder is searched automatically. If you have DLC, click '
        '"Browse…" and choose the addcont folder, or the {title_id} folder inside it.',
    '没有找到 DLC。请选 addcont 或其中 {title_id} 这一级；每个 DLC 是一个以 16 位编号命名的'
    '子文件夹，而且要先解包。':
        'No DLC found. Choose the addcont folder or the {title_id} folder inside it; each DLC is a '
        'subfolder named with a 16-character id, and must be unpacked first.',
    '找到 {count} 个 DLC：{names}': 'Found {count} DLC folders: {names}',
    '找到 {count} 个 DLC（在 {folder} 里）：{names}': 'Found {count} DLC folders (in {folder}): {names}',
    '启动时叠加更新补丁（不勾选则只运行本体）':
        'Apply the update when starting (unchecked: run the base game only)',
    '从自己的 PKG 解包（首次使用）': 'Unpack from your own PKG (first-time setup)',
    '解包本体 PKG…': 'Unpack game PKG…',
    '解包更新补丁 PKG…': 'Unpack update PKG…',
    '只支持从你自己的主机导出的 fake PKG（fPKG）；零售加密 PKG 需要主机密钥，不支持。'
    '本项目不提供任何游戏文件。解包可中断，再次运行会继续。':
        'Only fake PKGs (fPKG) dumped from your own console are supported; encrypted retail PKGs need '
        'console keys and are not. This project provides no game files. Unpacking can be interrupted '
        'and continues when run again.',
    '打开存档文件夹': 'Open save folder',
    '查看日志': 'View log',
    # ---- Display page
    '显示模式': 'Display mode',
    '垂直同步': 'V-Sync',
    '防止画面撕裂（略增输入延迟）': 'Prevents tearing (adds a little input lag)',
    '帧率显示': 'FPS counter',
    '在画面角落显示 FPS': 'Show FPS in a corner of the screen',
    '重置': 'Reset',
    '亮度（1.00 = 原样）': 'Brightness (1.00 = original)',
    '各向异性过滤': 'Anisotropic filtering',
    '时间抗锯齿': 'Temporal AA',
    'FXAA': 'FXAA',
    '配合 FSR 3 / DLSS 可再平滑光效边缘，略微变软。':
        'With FSR 3 / DLSS it smooths the edges of effects further, slightly softer.',
    '抗锯齿': 'Anti-aliasing',
    'FSR RCAS 锐化': 'FSR RCAS sharpening',
    '强度 0–100：数值越大，边缘越锐利，也越容易出现白边。':
        'Strength 0–100: higher values sharpen edges more, and white fringes show up sooner.',
    '锐化': 'Sharpening',
    '帧生成': 'Frame generation',
    'FSR 3 帧生成（实验性）': 'FSR 3 frame generation (experimental)',
    '在两帧之间插入一帧，需要开启时间抗锯齿、120Hz 以上显示器，并使用全屏或无边框全屏。':
        'Inserts a frame between two frames; needs temporal AA, a 120 Hz or faster display, and '
        'fullscreen or borderless fullscreen.',
    '运动矢量': 'Motion vectors',
    '人物运动矢量': 'Character motion',
    '告诉 FSR 3 / DLSS 每个人物怎么移动（减少人群中的闪烁和拖影）；画面异常时可关闭':
        'Tells FSR 3 / DLSS how each character moves (less flicker and ghosting in crowds); '
        'turn off if the picture looks wrong',
    '画面比例': 'Aspect ratio',
    '渲染分辨率': 'Render resolution',
    '镜头距离': 'Camera distance',
    '景深': 'Depth of field',
    '远景 / 近景模糊': 'Distance / near blur',
    '战斗中远处背景（和贴近镜头的物体）的模糊。强度 0–100：100 为游戏原样，'
    '数值越小越清晰；关闭等于 0。':
        'The blur of the distant background (and of things right in front of the camera) in battle. '
        'Strength 0–100: 100 is the game as it is, lower is sharper; off is the same as 0.',
    '超宽画面：3D 场景铺满全宽，界面和过场影片保持 16:9 居中；16:9 屏幕上会上下留黑边。':
        'Ultrawide: the 3D scene fills the full width; the HUD, menus and cutscenes stay 16:9 and centered. '
        'On a 16:9 screen it is letterboxed.',
    '3D 场景按 2560×1440 或 3840×2160 绘制（实验性，只用于 16:9，对显卡要求高，'
    '界面仍按 1080p 绘制后放大）；选了超宽画面时按 1920×1080。':
        'The 3D scene is drawn at 2560×1440 or 3840×2160 (experimental, 16:9 only, demanding on the GPU; '
        'the HUD is still drawn at 1080p and scaled up); with an ultrawide aspect ratio it is 1920×1080.',
    '战斗中镜头离人物的远近。': 'How far the battle camera is from your character.',
    '以上设置都在下次启动游戏时生效；把鼠标停在选项上会显示详细说明。':
        'All of these take effect the next time the game starts; hover an option to see what it does.',
    '游戏中 Alt+Enter 切换窗口 / 无边框全屏；Insert 或手柄 LT + 按下右摇杆打开设置菜单（可退出游戏）；'
    'Alt+F4 直接退出。':
        'In game: Alt+Enter switches between windowed and borderless fullscreen; Insert or LT + right stick '
        'press on the controller opens the settings menu (with Quit game); Alt+F4 quits at once.',
    # ---- Keyboard page
    '恢复官方 PC 版键位': 'Restore official PC keys',
    '点击按钮后按下新按键即替换；Ctrl+点击：追加一个备用键（如 L|Return）；右键：清空。'
    '默认值参考 KOEI TECMO 官方 PC 版（DW8XL Complete Edition）说明书的键盘设置。'
    'Insert、Alt、F11、F12 为保留键。':
        'Click a button, then press the new key to replace it; Ctrl+click: add an alternative key '
        '(e.g. L|Return); right-click: clear. The defaults follow the keyboard settings in the manual of '
        'the official KOEI TECMO PC version (DW8XL Complete Edition). Insert, Alt, F11 and F12 are reserved.',
    '追加的备用键': 'alternative key',
    '新按键': 'new key',
    '请按下「{key}」的{what}…': 'Press the {what} for "{key}"…',
    '{key} 是保留键，请换一个': '{key} is reserved, choose another key',
    # ---- Controller page
    '预设：': 'Presets:',
    'Xbox 习惯（A 确认 / B 返回）': 'Xbox style (A confirm / B back)',
    'PS4 港版原样（B=○ 确认 / A=✕ 返回）': 'As on the Asian PS4 (B=○ confirm / A=✕ back)',
    '震动强度': 'Vibration',
    '鼠标': 'Mouse',
    '把鼠标锁在游戏窗口内': 'Keep the mouse inside the game window',
    '摇杆、十字键以及模拟扳机 LT/RT（= L2 呼唤战马 / R2 地图）保持原位。':
        'The sticks, the D-pad and the analog triggers LT/RT (= L2 call horse / R2 map) stay as they are.',
    # ---- Build page
    '编译并安装运行时': 'Build and install the runtime',
    '删除工具链（释放空间）': 'Delete toolchain (free space)',
    '下载源': 'Download from',
    '首次编译会自动下载便携版 MSYS2 编译工具链（约 1.5 GB，放在 UserData\\toolchain，'
    '不会安装到系统），然后用随附的源代码编译 dw8xl-runtime.exe 并安装到 Runtime\\bin。'
    '在中国大陆下载很慢时，可把「下载源」改为清华或中科大镜像。':
        'The first build downloads a portable MSYS2 build toolchain (about 1.5 GB, kept in UserData\\toolchain, '
        'nothing is installed on the system), then builds dw8xl-runtime.exe from the included source and '
        'installs it to Runtime\\bin. If downloads are slow in mainland China, set "Download from" to the '
        'Tsinghua or USTC mirror.',
    '运行时：{}': 'Runtime: {}',
    '未安装': 'not installed',
    '工具链：{}': 'Toolchain: {}',
    '已就绪 {}': 'ready, {}',
    '未下载（编译时自动下载）': 'not downloaded (downloaded when building)',
    '源代码：{}': 'Source: {}',
    '未找到': 'not found',
    '找不到源代码（Source\\dw8xl-source.zip）。': 'The source code (Source\\dw8xl-source.zip) was not found.',
    '将下载编译工具链（首次约 1.5 GB）并从源代码编译运行时，首次需要 15–40 分钟。继续？':
        'This downloads the build toolchain (about 1.5 GB the first time) and builds the runtime from source; '
        'the first build takes 15–40 minutes. Continue?',
    '解压源代码 …': 'Extracting source …',
    '安装运行时 …': 'Installing runtime …',
    '编译失败，见下方日志': 'Build failed, see the log below',
    '\n\n提示：文件夹路径含有空格或非英文字符，编译工具可能无法处理，'
    '请把整个文件夹移到例如 D:\\Games\\DW8XL 后重试。':
        '\n\nHint: the folder path contains spaces or non-English characters, which the build tools may not '
        'handle. Move the whole folder to e.g. D:\\Games\\DW8XL and try again.',
    '编译失败：{error}\n\n最后的输出：\n{tail}{hint}\n\n完整日志：{log}\n反馈问题时请附上这个文件。':
        'Build failed: {error}\n\nLast output:\n{tail}{hint}\n\nFull log: {log}\n'
        'Please attach this file when reporting a problem.',
    '运行时已编译并安装': 'Runtime built and installed',
    '运行时已编译并安装。': 'The runtime was built and installed.',
    '没有已下载的工具链。': 'No toolchain has been downloaded.',
    '删除工具链 {toolchain} 和编译临时目录 {build}？\n\n'
    '已安装的运行时（{runtime}）不受影响，游戏照常可以启动；只是以后重新编译时需要再下载工具链。':
        'Delete the toolchain {toolchain} and the build folder {build}?\n\n'
        'The installed runtime ({runtime}) is kept and the game still starts; '
        'only a new build will download the toolchain again.',
    # ---- Advanced page
    '性能统计': 'Performance stats',
    '每 10 秒写入日志': 'Write to the log every 10 seconds',
    '每 10 秒把帧率、帧时间和 GPU 耗时写入日志': 'Write FPS, frame times and GPU times to the log every 10 seconds',
    '诊断模式': 'Diagnostics',
    'F11 抓帧（很慢）': 'F11 frame capture (very slow)',
    'F11 抓帧到 UserData\\user\\captures，并转储渲染目标（很慢）':
        'F11 captures a frame to UserData\\user\\captures and dumps render targets (very slow)',
    '共享内存': 'Shared memory',
    'CPU 与 GPU 共用（实验性）': 'Shared with the GPU (experimental)',
    'CPU 与 GPU 共用特效粒子内存（实验性；解决火计等特效掉帧，画面异常时可关闭）':
        'CPU and GPU share the particle effect memory (experimental; fixes slowdowns with fire attacks and '
        'other effects; turn off if the picture looks wrong)',
    '打开数据文件夹': 'Open data folder',
    '清除着色器缓存': 'Clear shader cache',
    '导入 shadPS4 存档…': 'Import shadPS4 saves…',
    '{title}：非官方的 PS4 版《真三国无双7 猛将传》PC 运行时，GNU GPL v2。'
    '不包含任何游戏文件。基于 SanctuaryPort 与 shadPS4（见 NOTICE.md）。':
        '{title}: an unofficial PC runtime for the PS4 version of Dynasty Warriors 8: Xtreme Legends, GNU GPL v2. '
        'Contains no game files. Based on SanctuaryPort and shadPS4 (see NOTICE.md).',
    '语言更改将在重新启动启动器后生效。': 'The language changes after restarting the launcher.',
    # ---- status and messages
    '请选择游戏目录，或在下方用自己的 PKG 准备游戏。':
        'Choose the game folder, or prepare the game from your own PKG below.',
    '无效：{error}': 'Invalid: {error}',
    '  （未测试的版本，可能无法运行）': '  (untested version, may not work)',
    '未设置，只运行游戏本体。有更新补丁时，点「浏览…」选择补丁解包后的文件夹'
    '（里面有 eboot.bin 和 sce_sys），或用下面的「解包更新补丁 PKG…」。':
        'Not set: only the base game runs. If you have an update, click "Browse…" and choose the unpacked '
        'update folder (with eboot.bin and sce_sys), or use "Unpack update PKG…" below.',
    '无法读取：{error}': 'Cannot read: {error}',
    '，开始游戏时会叠加在本体上使用。': '; it is applied over the base game when the game starts.',
    '。勾选下面的选项后才会使用，现在只运行本体。':
        '. It is used only when the option below is checked; now only the base game runs.',
    '勾选了「叠加更新补丁」，但还没有选择补丁目录。':
        '"Apply the update" is checked, but no update folder is chosen.',
    '另一个任务正在进行。': 'Another task is running.',
    '选择你自己的 PKG': 'Choose your own PKG',
    '所有文件': 'All files',
    '无法读取 PKG：{error}': 'Cannot read the PKG: {error}',
    '选择解包到的文件夹（建议空文件夹）': 'Choose the folder to unpack to (an empty folder is best)',
    '把\n{pkg}\n解包到\n{target}\n？{title_id}': 'Unpack\n{pkg}\nto\n{target}\n?{title_id}',
    '解包中 {done:.1f} / {total:.1f} GB，{rate:.0f} MB/s': 'Unpacking {done:.1f} / {total:.1f} GB, {rate:.0f} MB/s',
    '解包失败：{error}': 'Unpacking failed: {error}',
    '解包失败': 'Unpacking failed',
    '解包完成（{minutes:.1f} 分钟）': 'Unpacked ({minutes:.1f} minutes)',
    '设置已保存': 'Settings saved',
    '请先选择有效的游戏目录（含 eboot.bin 和 sce_sys/param.sfo）。':
        'Choose a valid game folder first (with eboot.bin and sce_sys/param.sfo).',
    '更新补丁：{problem}\n\n请改正补丁目录，或取消勾选「启动时叠加更新补丁」只运行本体。':
        'Update: {problem}\n\nFix the update folder, or uncheck "Apply the update when starting" '
        'to run the base game only.',
    '还没有运行时程序（dw8xl-runtime.exe），请先在「编译运行时」页编译。':
        'There is no runtime (dw8xl-runtime.exe) yet. Build it on the "Build runtime" page first.',
    '游戏异常退出（代码 {code}）。是否打开日志？': 'The game exited with an error (code {code}). Open the log?',
    '还没有日志。': 'There is no log yet.',
    '选择 shadPS4 的存档文件夹（…\\savedata\\1\\CUSA00159，或其中的 SAVEDATA00）':
        'Choose the shadPS4 save folder (…\\savedata\\1\\CUSA00159, or a SAVEDATA00 inside it)',
    '这个文件夹里没有找到存档。\n\n请选 shadPS4 的 user\\savedata\\1\\CUSA00159 文件夹，'
    '或其中的存档文件夹（里面有 APP.BIN）。':
        'No saves found in this folder.\n\nChoose the shadPS4 folder user\\savedata\\1\\CUSA00159, '
        'or a save folder inside it (with APP.BIN).',
    '、': ', ',
    '\n\n这些存档会被替换：{same}（替换前会自动备份到 UserData\\user\\savedata_backups）。':
        '\n\nThese saves will be replaced: {same} (backed up first to UserData\\user\\savedata_backups).',
    '把 shadPS4 存档 {names} 导入 {title_id}？{warning}': 'Import the shadPS4 saves {names} into {title_id}?{warning}',
    '导入失败：{error}': 'Import failed: {error}',
    '\n原有存档已备份到 {backup}': '\nThe previous saves were backed up to {backup}',
    '已导入：': 'Imported: ',
    'shadPS4 存档已导入': 'shadPS4 saves imported',
    '清除着色器缓存？下次进入游戏会重新编译着色器（短暂卡顿）。':
        'Clear the shader cache? The shaders are compiled again the next time you play (brief stutters).',
    '着色器缓存已清除': 'Shader cache cleared',
    # ---- scripts/toolchain.py (Build page progress)
    '下载 MSYS2 …': 'Downloading MSYS2 …',
    '下载 MSYS2 … {}%': 'Downloading MSYS2 … {}%',
    '解压 MSYS2 …': 'Extracting MSYS2 …',
    '初始化 MSYS2 …': 'Setting up MSYS2 …',
    '初始化软件包密钥 …': 'Setting up package keys …',
    '更新软件包数据库 …': 'Updating package database …',
    '安装编译工具与依赖库（约 1.5 GB）…': 'Installing build tools and libraries (about 1.5 GB) …',
    '工具链安装不完整': 'the toolchain installation is incomplete',
    '编译运行时（首次约 15–30 分钟）…': 'Building the runtime (first build about 15–30 minutes) …',
    '没有生成 dw8xl-runtime.exe': 'dw8xl-runtime.exe was not built',
}

LANG = choose_language()
