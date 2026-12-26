# FDM-Fleet 01-A 最小空壳冒烟

本目录只验证 Qt Quick/QML、Qt Quick 3D、safe-2d、系统托盘、Shape 图表、SQLite 和离线部署。它不创建 src/common，也不包含业务代码。

## 构建

从仓库顶层执行。工具链位置通过变量传入，源码不保存本机路径。

    $repo = (Get-Location).Path
    $qtRoot = $env:FDM_QT_ROOT
    $mingwBin = $env:FDM_MINGW_BIN
    $ninja = $env:FDM_NINJA
    $env:Path = "$mingwBin;$env:Path"
    cmake -S $repo -B (Join-Path $repo 'build/smoke-mingw-qt612') -G Ninja -DCMAKE_PREFIX_PATH=$qtRoot -DCMAKE_MAKE_PROGRAM=$ninja -DFDM_BUILD_COMMON=OFF -DFDM_BUILD_SMOKE_SHELL=ON
    cmake --build (Join-Path $repo 'build/smoke-mingw-qt612') --parallel

## 低模离线转换

OBJ 只作为本地输入，Balsam 会在 assets/meshes 下生成三个运行期 mesh 资源。

    $assetDir = Join-Path $repo 'tools/smoke_shell/assets'
    & (Join-Path $qtRoot 'bin/balsam.exe') --outputPath $assetDir (Join-Path $assetDir 'printer_proxy.obj')

## 自动自检

数据库路径放在被忽略的构建目录中。自检在首帧后输出结构化报告，任一项失败返回非零退出码。

    $exe = Join-Path $repo 'build/smoke-mingw-qt612/tools/smoke_shell/fdm_smoke_shell.exe'
    & $exe --self-test --db-path (Join-Path $repo 'build/smoke-mingw-qt612/self-test.sqlite')
    & $exe --self-test --safe-2d --simulate-no-tray --db-path (Join-Path $repo 'build/smoke-mingw-qt612/self-test-safe.sqlite')

普通启动不带 self-test，可手动拖拽 3D 低模、切换 2D 图表、触发 SQLite、最小化到托盘、恢复和退出。simulate-no-tray 会保留主窗口。

## 中文空格目录离线部署

    $package = Join-Path $repo 'build/测试打包 01'
    & (Join-Path $qtRoot 'bin/windeployqt.exe') --release --compiler-runtime --qmldir (Join-Path $repo 'tools/smoke_shell') --dir $package $exe

在干净子进程中移除 Qt 与 MinGW 目录后，直接以 $package 下的绝对路径运行默认模式、safe-2d 和 simulate-no-tray，并把 SQLite 数据库放在同一隔离目录。
