# SerialLab

SerialLab 是面向 macOS、Windows 和 Linux 的低占用串口调试工具。第一阶段使用 C11、GTK 4 和 libserialport，界面采用“现代仪器台”风格。

## 界面预览

![SerialLab 多串口标签主界面](artifacts/design-qa/multitab-v4-final.jpg)

主窗口可同时管理多个独立串口会话。每个标签均拥有自己的连接参数、收发监视器、发送配置、多发命令和离线日志。

## 下载

最新预编译程序可从 [GitHub Releases](https://github.com/longyundafei/seriallab/releases/latest) 下载：

- macOS 26 或更高版本，Apple Silicon（ARM64）
- Windows 10/11，x64

当前发布包采用临时/无证书签名，系统首次打开时可能显示未知开发者或 SmartScreen 提示。

## 当前能力

- 单个主窗口支持多个可创建、切换、重命名、排序和关闭的串口标签
- 每个标签拥有独立串口连接、收发缓存、自动发送、多发命令和日志配置
- 标签直接显示连接状态、端口、波特率和后台接收未读数量
- 连接中的标签采用二次确认关闭，避免意外断开设备
- 自动枚举串口，并配置 50 bps 至 2 Mbps 波特率、数据位、奇偶校验、停止位和软/硬件流控
- 在 macOS 上补充扫描 `socat` 等工具创建的 `/dev/ttys*` 伪终端
- “工具 → 虚拟串口对”可创建、管理和删除相互连通的测试端口
- 创建或删除虚拟串口对后，所有已打开标签的端口列表会同步刷新
- macOS/Linux 直接使用 C/POSIX PTY 与内部事件桥接，不依赖 `socat` 或脚本
- Windows 可调用已安装的 com0com 驱动创建和删除真实虚拟 COM 口
- 阻塞式后台读取，空闲时不进行忙轮询
- 单生产者/单消费者无锁环形缓冲区
- 合并 UI 通知，避免逐字节刷新界面
- ASCII、HEX、混合三种接收显示方式
- 默认跟随最新收发内容的自动滚动，可关闭以查看历史数据
- 毫秒级时间戳，时间戳和 RX/TX 方向信息可独立显示或隐藏
- 文本与 HEX 发送
- 可选无行尾、CR、LF 或 CRLF
- 毫秒级定时自动发送，可指定次数或持续发送到手动停止
- 现代仪器台分组发送面板、胶囊式切换按钮和统一圆角下拉控件
- 显示配置和发送配置默认折叠，按需展开以保留更大的数据监视区域
- 连接成功后端口栏自动向上收起，移入顶部感应条即可临时展开；断开后恢复常驻
- 可折叠的多条字符串发送侧栏，支持最多 99 条独立记录
- 每条记录包含字符串/HEX、行尾和配置驱动的发送按钮
- 多条发送采用无卡片边框的单行紧凑布局
- 每条可配置发送顺序和相对延迟，支持按序持续循环发送
- 各标签的多条发送记录分别保存到用户配置目录的 `seriallab/quick-strings*.ini`
- 数据监视器最多保留 20,000 行，持续接收时自动移除最早内容
- 支持将当前显示缓冲区和后续收发内容写入离线日志
- 日志文件使用年月日时分秒命名，单文件达到 10 MiB 后自动轮转
- 日志目录可选择并持久化；未设置时保存到应用所在目录
- 正文采用平台原生 UI 字体回退链，日志和发送内容使用等宽字体回退链
- 1 MiB 有界接收缓冲区，满载时记录丢弃量而不是无限增长

多条发送按钮的文字由配置文件中的 `button_text` 决定；留空或缺失时使用两位数字编号。旧版本的 `name` 字段会在加载后自动迁移：

```ini
[command-1]
button_text=查询版本
payload=AT+VERSION?
hex=false
ending=CRLF
order=1
delay_ms=500
```

`order=0` 表示不加入循环序列；大于 0 时按数值升序发送，相同顺序号按列表位置发送。`delay_ms` 表示该条命令距离上一条命令的等待时间；最后一条完成后循环回到第一条。

## 构建依赖

- C11 编译器
- CMake 3.21+
- pkg-config
- GTK 4
- libserialport

### macOS

```sh
brew install cmake pkg-config gtk4 libserialport
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/seriallab
```

生成包含 GTK 和 libserialport 依赖的 ARM64 应用包：

```sh
python3 scripts/package_macos.py --exe build/seriallab --output dist/SerialLab.app
```

### Ubuntu / Debian

```sh
sudo apt install build-essential cmake pkg-config libgtk-4-dev libserialport-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/seriallab
```

Linux 用户可能还需要把当前账号加入串口设备对应的用户组，例如 `dialout`，然后重新登录。

### Windows（MSYS2 UCRT64）

```sh
pacman -S mingw-w64-ucrt-x86_64-toolchain \
          mingw-w64-ucrt-x86_64-cmake \
          mingw-w64-ucrt-x86_64-pkgconf \
          mingw-w64-ucrt-x86_64-gtk4 \
          mingw-w64-ucrt-x86_64-libserialport
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

项目也提供了在 macOS 上使用 MinGW-w64 和 MSYS2 UCRT64 软件包交叉编译、生成便携目录的工具链与脚本。Windows 测试包必须整体解压，并优先双击 `Launch-SerialLab.bat`，以便首次运行时生成 GTK 图像加载器缓存。

## 只构建和测试核心层

没有安装 GUI 依赖时仍可验证环形缓冲区：

```sh
cmake -S . -B build-core -DSERIALLAB_BUILD_GUI=OFF
cmake --build build-core --parallel
ctest --test-dir build-core --output-on-failure
```

## 低 CPU 设计

串口线程调用带超时的阻塞读取，数据到达后写入固定容量环形缓冲区。只有从“没有待处理通知”切换到“存在数据”时，才向 GTK 主循环投递一次任务。主线程批量取出当前数据并一次性追加到日志，空闲状态下没有固定帧率刷新定时器。

## 虚拟串口对

在侧栏打开“工具 → 虚拟串口对”，选择“新建串口对”。创建完成后，A 端写入的数据会从 B 端读出，B 端写入的数据也会从 A 端读出；两个端口会立即加入顶部端口列表。删除正在使用的串口对时，SerialLab 会先安全断开当前连接。

macOS 与 Linux 由 SerialLab 进程直接创建两个 PTY，并用低占用的阻塞式桥接线程互通，不执行外部命令，也不依赖脚本。关闭程序时这些 PTY 自动释放。

Windows 本身没有允许普通桌面程序直接创建 COM 设备的用户态 API，因此需要预先安装虚拟串口驱动。当前后端支持 [com0com](https://com0com.sourceforge.net/)；SerialLab 会查找 `setupc.exe`，创建两个自动编号的 COM 口，并且只在本次运行的管理列表中删除自己创建的端口。创建和删除设备通常需要以管理员身份运行。

## macOS 外部 PTY 测试

macOS 的 IOKit 不会枚举 `socat` 创建的 BSD PTY，而且 libserialport 对这类 PTY 的调制解调器状态查询会返回 `ENOTTY`。SerialLab 会额外扫描 `/dev/ttys*`，并在 libserialport 无法打开时自动使用 `termios + poll` 后备通道。

创建可读写的虚拟串口对：

```sh
socat -d -d pty,raw,echo=0,mode=660 pty,raw,echo=0,mode=660
```

必须保留运行中的 `socat` 进程。若省略 `mode=660`，部分环境生成的设备只有写权限，SerialLab 可以显示该设备但无法以收发模式打开。

## 下一阶段

- 会话标签和自定义名称的启动恢复
- Linux 打包与多平台 CI

## 开源许可证

SerialLab 使用 [MIT License](LICENSE)。
