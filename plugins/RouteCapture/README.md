# RouteCapture

基于 [LA-Sakuya/Cabbird 的 AzurPlugins](https://github.com/LA-Sakuya/Cabbird/commit/097f60f4c5228c42ec6f83b9bbf930ca4fac15ba) 与 [CarolBcsi/Kibo](https://github.com/CarolBcsi/Kibo) 的捕捉功能整合，保留 Azur 与各贡献者署名，许可 AGPL-3.0-only，参见仓库根目录 LICENSE

支持附近、全图、补充图鉴、名单与路线模式，捕捉和杀戮双名单、按族/进化线/系别规划路线、定点捕捉与击杀、特殊个体筛选与记录、图鉴查询、星结卡选择、批量投掷、轮次等待、自动放生与制作、等待期采矿返回（可选地图与矿物）、新芽山谷与弗利斯城邦双图轮替，以及登录页自动进入

- 放生可选资质保底（`releaseKeepRank`：S / SS / SSS，默认 S）；达到该资质的本次捕获个体照常保留
- `F7` 记录当前地图的路线点，`F6` 记录名单模式的待机点，`End` 停止捕捉、采矿及自动化
- 捕捉与击杀模式共用路线点，设置和点位由宿主配置服务保存
- 快捷键页可为开关、模式和操作绑定按键；布尔功能支持按住生效，松开恢复最新设置，快捷键配置会保存
- 路线文件为 `spot-points-export.json`，使用 Kibo 的 `version` / `worlds` / `spawns` 格式
- 名单文件为 `catch-targets.json`，包含 `targets` 和可选的 `killTargets`
- 特殊个体记录导出为 `special-records.txt`，文件保存在宿主分配的插件状态目录，完成操作后显示具体路径
- 图像识别放生与制作需要配置外部命令，支持 `{result}` 和 `{talents}` 占位符；Python 助手及其运行环境不参与默认构建与打包
- 自动化开始前会关闭本插件窗口；管理界面仍在捕获输入或游戏不在前台时，需关闭管理界面并切回游戏
- 界面与放生诊断仅在开发者模式显示，输出写入运行日志与插件状态目录

`assets/data/kibo_points.tsv` 和 `assets/cards/` 是发布输入，统一构建助手同步这些资源并嵌入点位资料，不需要额外仓库或游戏 dump

捕捉事务、名单筛选、路线与采矿均由 C++ 执行，通过公开 IL2CPP V2 校验完整类型、方法及字段形状；仅使用 typed XLua API 读取游戏已有图鉴/仓库资料及调用既有界面与登录函数，不生成或加载脚本

`profile/compatibility.profile.json` 保存碰撞掩码、伤害元素配置与排除物种，资料缺失时插件不可用，游戏对象访问仅在 Game 域执行，文件与外部自动化在 Worker 执行

开发时使用根目录的 `tools/check_plugin_i18n.ps1 -Plugin RouteCapture` 与 `tools/check_plugin_profiles.ps1 -Plugin RouteCapture` 校验；`tools/gen_kibo_points.py` 保留原始 `AzurPromiliaData/apc` 点位生成入口，普通构建不执行生成器
