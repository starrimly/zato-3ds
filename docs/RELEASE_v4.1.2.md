## v4.1.2 · 修复 HOME 菜单横幅的嘀嘀声

如果安装 v4.1.1 后，在 HOME 菜单选中游戏时只听到嘀嘀声，请更新到 v4.1.2。旧版构建时把《Light》转成了单声道。新版保留原剪辑的左右声道，已在 New Nintendo 3DS XL 上确认旋律正常播放。

感谢 [LowVH](https://github.com/LowVH) 在 [#2](https://github.com/starrimly/zato-3ds/issues/2) 中提供这段剪辑。发布检查现在会核对横幅音频的声道数、时长和左右声道数据。

下载 `zato-3ds.cia` 和 `SHA256SUMS.txt`，核对校验值后安装。存档和阅读记录格式不变。

## v4.1.2 · HOME Menu banner audio fix

If you heard beeps when selecting Z.A.T.O. on the HOME Menu in v4.1.1, please update to v4.1.2. The previous build converted “Light” to mono. This release keeps both stereo channels, and we confirmed that the jingle plays correctly on a New Nintendo 3DS XL.

Thanks to [LowVH](https://github.com/LowVH) for sharing the edit in [#2](https://github.com/starrimly/zato-3ds/issues/2). Release checks now verify the channel count, duration and audio samples in both channels of the packaged banner.

Download `zato-3ds.cia` and `SHA256SUMS.txt` and verify the checksum before installing. Existing saves and reading journals carry over.
