# DSDC-FlickerFix

[English](README.md) | **简体中文**

一个轻量、可逆的 `dxgi.dll` 代理 Mod，用于修复《死亡搁浅：导演剪辑版》（*Death Stranding Director's Cut*）中的菜单、文字与 HUD 高频闪烁问题，并提供可选的 **3D 灯光柔化** 与 **DLSS 参数现代化** 功能（通过配置文件开启）。

所有虚表槽位、RTTI 字段偏移和 NGX 全局指针均在运行时**自动动态定位**（无硬编码版本 RVA），**不修改磁盘上的 `DeathStranding.exe`**。

## 默认启用项

默认情况下**仅开启 UI 与 HUD 闪烁修复**；灯光柔化与 DLSS 参数优化默认关闭，需要时在 `ds_uiflicker_fix.ini` 中手动开启。

| 功能模块 | 默认状态 | 配置开关 | 说明 |
| --- | :---: | --- | --- |
| 菜单 / 文字透明度闪烁修复 | **开启** | `FixAllAlphaFlickerLoops=1` | 自动压平 30 Hz 循环阶跃式透明度闪烁动画（`softblink`、`hardblink`、地图/送货信息等） |
| HUD 提示与放大外圈闪烁修复 | **开启** | `FixHudBlinkers=1`、`FixHudStrobeBursts=1` | 压平短循环 `DSUIHUD*BlinkerAnimation` 闪烁并平滑长循环中的单帧爆闪 |
| 3D `FlickerLight` 灯光柔和化 | 关闭 | `SoftenFlickerLights=1` | 柔化硬跳变随机抖动灯光（如私人套间蓝光/全息投影）；`FlickerLightSteady=1` 可完全常亮 |
| DLSS 参数现代化 | 关闭 | `DlssTweaks=1` | 动态读取 `Create.Flags`，关闭已弃用 `DoSharpening`、开启 `AutoExposure`、切换 `Preset K`；默认尊重游戏内锐化滑条（`DlssForceNeutralSharpness=0`）并保留正常 DLSS 缩放（`DlssForceDLAA=0`） |

> **说明**：加载界面旋转五角星的单帧闪烁属于其自身精灵/控件动画，并非 `ElemBlinker` 驱动，本 Mod 不会改动它。

## 安装方法

> **重要**：必须将 **`dxgi.dll` 和 `ds_uiflicker_fix.ini` 两个文件同时放入游戏目录**！

1. 下载最新 Release 压缩包（`DSDC-FlickerFix_v1.0.0.zip`）。
2. 将 **`dxgi.dll`** 和 **`ds_uiflicker_fix.ini`** 一并解压到 `DeathStranding.exe` 同级目录：
   - **Epic Games：** `...\DeathStrandingDC\`
   - **Steam：** `...\Steam\steamapps\common\DEATH STRANDING DIRECTORS CUT\`
3. *（可选）* 编辑 `ds_uiflicker_fix.ini` 按需开启 `SoftenFlickerLights=1` 或 `DlssTweaks=1`。
   - 开启 `DlssTweaks=1` 时，建议配合 **DLSS 3.10+** 的 `nvngx_dlss.dll` 使用（可通过 NVIDIA App 或 DLSS Swapper 更新，请先备份原文件；**本 Mod 不包含任何 NVIDIA 专有 DLL**）。
4. 正常启动游戏即可。

## 卸载方法

直接删除游戏目录中的 `dxgi.dll`、`ds_uiflicker_fix.ini`（以及开启过日志时生成的 `ds_uiflicker_fix.log`）。

## 配置与兼容性

- 所有配置项均有注释，支持 ASCII 以及带/不带 BOM 的 UTF-8 编码。
- 设置 `Log=1` 可在同级目录生成 `ds_uiflicker_fix.log`，用于查看自动定位到的地址与生效记录。
- **显卡兼容性（NVIDIA / AMD / Intel 全平台）**：UI、HUD 与灯光柔化均作用于 Decima 引擎 CPU 侧动画/光照数据，**零 NVIDIA/DLSS 依赖**，在 AMD、Intel 与 NVIDIA 显卡上表现完全一致。即使在非 NVIDIA 显卡（或未开启 DLSS）下误开 `DlssTweaks=1`，监视线程也会在未检测到 NGX 指针时自动静默退出，不触碰任何图形 API（也不按 VendorId 硬性拦截，避免影响 OptiScaler 等转译工具）。
- **与 ReShade / Special K 联用**：将对方工具的 `dxgi.dll` 重命名为 `dxgi_chain.dll`，并在 `ds_uiflicker_fix.ini` 中设置 `ChainLoadDll=dxgi_chain.dll`。
- **多版本兼容性**：基于 Decima RTTI、PE `.pdata` 调用图与 NGX 字符串引用动态定位。已在 Epic Games 版 `1.004.0`（`dsq 179/4027081`）验证通过；遇到无法解析的子模块会自动跳过，非《死亡搁浅》进程自动退化为透明 DXGI 代理。

## 从源码编译

需要 Visual Studio Build Tools（x64 MSVC，C++17）：

```bat
build.bat         :: 编译 dxgi.dll (/W4 /O2)
build.bat test    :: 编译 dxgi.dll 并运行离线定位单元测试
```

## 发布打包说明

发布 GitHub Release 压缩包时，请确保根目录同时包含：
- `dxgi.dll`
- `ds_uiflicker_fix.ini`
- `README.md` / `README.zh-CN.md`（可选）

## 开源协议

本项目采用 [GNU General Public License v3.0](LICENSE)（GPL-3.0）协议开源。
