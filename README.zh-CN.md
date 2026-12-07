# OneKVM RDP

基于 FreeRDP 3.24.2 的 RDP 服务插件，提供 H.264 视频、PCM 音频和键鼠控制，
同时允许一个客户端连接。没有音频输入时，视频和键鼠仍可使用。

先设置独立的 RDP 用户名、密码和绑定地址，再启用插件。默认端口为 3389，
默认只监听本机回环地址；局域网访问需选择相应接口。连接使用 TLS，首次连接需
信任设备生成的证书。RDP 账号独立于 Web UI 账号。

客户端必须支持 RDP 图形流水线的 AVC420/H.264；连接前将设备视频编码设为
H.264。播放音频需要启用 RDP 音频重定向并有可用的音频输入。在 Windows 远程桌面中选择
**本地资源 → 远程音频 → 设置 → 在此计算机上播放**。不提供剪贴板、磁盘、打印机或麦克风重定向。

FreeRDP 客户端示例（交互输入密码）：

```sh
xfreerdp3 /v:设备地址:3389 /u:onekvm /sec:tls /gfx:AVC420 /cert:tofu
```

服务支持 NLA/CredSSP，可用 Windows 自带远程桌面的默认安全设置连接。
登录时使用插件中设置的 RDP 用户名和密码。

音频需要 Core 提供 `onekvm-core/docs/protocol-audio-v1.md` 所述的 PCM 输出，
扩展发送 48 kHz、16 位双声道 PCM，码率约为 1.54 Mbit/s，另有协议开销。
构建和许可说明见 [README.md](README.md)。
