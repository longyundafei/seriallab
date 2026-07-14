SerialLab Windows x64 测试版

系统要求：64 位 Windows 10 或 Windows 11。

首次运行：
1. 解压整个压缩包，不要只复制 SerialLab.exe。
2. 双击 Launch-SerialLab.bat。首次启动会生成 GTK 图像加载器缓存。
3. 如果 Windows SmartScreen 提示未知发布者，请选择“更多信息”后再选择“仍要运行”。

程序没有数字签名。配置文件由程序自动保存在当前 Windows 用户的配置目录中。

虚拟串口对：
1. Windows 创建虚拟 COM 设备需要驱动，SerialLab 当前支持 com0com。
2. 请先安装 com0com，并确认 setupc.exe 位于 PATH 或 com0com 安装目录。
3. 创建和删除虚拟串口对时，可能需要以管理员身份运行 SerialLab。
4. SerialLab 直接调用驱动管理程序，不依赖 PowerShell、批处理或其他脚本。
