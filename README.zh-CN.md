# AE Hard Blur

[English](README.md) | **中文** | [日本語](README.ja.md)

六个 After Effects 位移模糊效果，从 AviUtl 的 **T_RotBlur_Module**（作者：ティム / Tim）移植。

每个效果都是独立的 `.aex`，在效果菜单的 **Hard Blur** 分类下。

[![最新版本](https://img.shields.io/github/v/release/Justin186/ae-hard-blur?display_name=tag)](https://github.com/Justin186/ae-hard-blur/releases/latest) — **[下载最新版本](https://github.com/Justin186/ae-hard-blur/releases/latest)**（After Effects 2026，Windows x64）

---

## 效果一览

| 效果 | 说明 | 参数 |
|---|---|---|
| **Rotate Hard Blur** | 旋转硬模糊：以中心为轴，按随机台阶分档旋转 | 中心、模糊量(度)、凹凸量、随机宽度、圆度、基准、模式、简易修正 |
| **Radial Hard Blur** | 放射硬模糊：按方位角分档的阶梯式推拉 | 中心、模糊量、凸数、随机宽度、圆度、基准、模式、简易修正 |
| **Directional Hard Blur** | 方向硬模糊：沿指定方向分档位移 | 模糊量、凹凸大小、角度、随机宽度、圆度、基准、模式、简易修正 |
| **Whirlpool Blur** | 漩涡：按半径平方分布的旋转 | 中心、漩涡量(度)、变化 |
| **Rotate Blur** | 旋转模糊（平滑） | 中心、模糊量(度)、基准位置、降采样、质量、算法 |
| **Radial Blur** | 放射模糊（平滑） | 中心、模糊量、基准位置、算法 |

### 参数含义

- **中心**：图层像素坐标，默认 50,50（AE 会换算成图层中心）。切预览分辨率时不会漂移。
- **凹凸量 / 凸数 / 凹凸大小**：分档密度。数值越大台阶越细。
- **随机宽度**：台阶高度的随机幅度，100% 时完全随机。
- **圆度**：台阶之间的插值曲线，0 为纯硬阶梯。
- **基准 / 基准位置**：整体偏移，把模糊区间推向一侧。
- **降采样**（仅旋转模糊）：0 为最高采样密度。每加 1 档，累积趟数减半 —— 渲染更快，过渡略粗糙。
- **质量**（仅旋转模糊）：高档（默认）用双线性采样，对应 AviUtl 的高精度模式；低档改为最近邻采样，更快，但档位会贴到整像素上。
- **算法**（旋转模糊 / 放射模糊）：多趟累积（默认）是 AviUtl 的多趟级联；单趟采样每像素只沿圆弧取一次样，速度快数倍，观感略柔。
- **模式**：随机种子。同一个值结果可复现；填 0 表示逐帧变化。
- **角度**（仅方向硬模糊）：改为 AE 原生圆盘，0 = 上、90 = 右（默认 90）；台阶始终与该方向垂直。
- **简易修正 / 系数**（三个硬模糊，默认关闭）：AviUtl 的「簡易補正」，在硬模糊之前先做一次非常轻的平滑模糊，把阶梯边缘化开。系数为缩放比例（100% = 原版公式，0% = 关闭）。方向版使用 AviUtl2 的方向模糊内核，旋转/放射版分别使用轻量旋转/缩放模糊。
- **变化**（仅漩涡）：0 = 角度按 (r/R)²，1 = 按 r/R（中心附近扭得更紧）。
- **保持大小**（勾选框，默认勾选）：勾选时图层尺寸不变；取消勾选则按模糊量扩大画布，让模糊能溢出图层。
- **边界处理**（下拉）：保持大小勾选时越界采样的处理方式 —— 钳制（默认）、反射、平铺、透明（旋转硬模糊默认）。不保持大小时边距为空，四种都等同于透明。

## 行为说明

- **越界采样**：保持大小勾选时由「边界处理」决定 —— 钳制/反射/平铺会把画布外补满再采样，透明则丢弃；不保持大小时画布扩张但边距为空（AviUtl 的「領域拡張」），越界采样一律丢弃。颜色统一在预乘空间合并，半透明边缘不会发暗。
- **保持大小**：勾选时图层尺寸不变，越界取边缘像素；取消勾选时利用 `PF_OutFlag_I_EXPAND_BUFFER`，在 `PF_Cmd_FRAME_SETUP` 里按模糊量扩大输出缓冲（AE 无法改图层尺寸，这是等效实现）。
- **叠加**：如果前一个效果扩张过画布，后一个效果会直接把这张更大的图当作自己的画布，所以叠加时不会整体漂移。
- **Smart Render 关闭**：本效果始终整帧采样，Smart Render 没有速度收益，且其预渲染缓存曾导致关键帧渲染参数错配。代价是 32bit 工程按 16bit 处理。
- **性能**：旋转硬模糊与漩涡用半径查表（0.25px 一档），放射硬模糊用 4096 项角度查表；平滑模糊的每一趟按行分带多线程运行，硬模糊同样按行分块、最多 8 线程。

## 构建

依赖：Visual Studio 2022（MSVC x64）、After Effects SDK。
工程默认路径为 `D:\AE2026\AE_SDK`，在其他机器上需要修改 `HardRadialBlur/Win/HardRadialBlur.vcxproj`
里的 `AdditionalIncludeDirectories` 与 PiPL 工具路径。

```powershell
# 一次编译 6 个 aex -> bin\
.\HardRadialBlur\build.ps1

# 复制到 AE 的插件目录（脚本内路径按需修改）
.\HardRadialBlur\deploy.ps1
```

`build.ps1` 会为每个效果分别调用 MSBuild（`/p:HrbEffectId=N /p:HrbName=xxx`），并用 `dumpbin` 校验 `EffectMain` 导出。

## 目录结构

```
HardRadialBlur/
├─ HrbCore.h / HrbCore.cpp    算法内核（六种效果、多趟平滑、半径查表）
├─ HrbEffect.cpp              AE 回调、每个效果的参数与入口
├─ HrbPiPL.r                  PiPL 资源（按 HRB_EFFECT 切换 6 个名字）
├─ Win/HardRadialBlur.vcxproj 可复用的工程（一次编译一个效果）
├─ build.ps1 / deploy.ps1
└─ deploy_when_closed.ps1     AE 运行时等待其退出后再复制
```

## 已知限制

- 平滑模糊的迭代趟数由「最外圈最小步长 ≤ 0.5px」推定，原版是一个未完全还原的 `pow` 公式，观感接近但不保证逐像素一致。
- 「保持大小」取消勾选时才会保留画到界外的内容。
- 32bit 工程按 16bit 处理（见上）。

## 致谢

算法来自 ティム（Tim）的 AviUtl 脚本模块 **T_RotBlur_Module**；本仓库是其在 After Effects SDK 下的重实现。
