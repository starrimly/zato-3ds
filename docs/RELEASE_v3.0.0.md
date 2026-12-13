## Z.A.T.O. for Nintendo 3DS · v3.0.0

This update fixes translucent portraits in the classroom and café. When a character changes
expression in place, only the newest visible pose is drawn. Old saves keep their layers.

- Press **L** for opening subtitles. Long lines paginate and bilingual nameplates show both names.
- Two Russian recitations pair the original voice with Russian and English text above and timed Chinese verse below.
- The lower screen follows the script position, music and date. Settings include the original presentation,
  speaker focus, vignette and optional typewriter sounds.
- Save cards show the scene, chapter and time. **X** on a Load screen reads the separate chapter save.
  Manual slots retain their existing format. Back up `/3ds/zato-3ds/` before installing.

## 简体中文

修复第一章教室和第二章开篇咖啡馆换表情时人物变淡的问题。重校人名、开篇、诗歌与结尾，补上长句翻页。
片头按 L 切换字幕。读档页按 X 读取 `save_auto.dat`，原手动档继续使用。

The Windows packager checks the CIA contents. A headless playthrough checks dialogue,
portrait state and save recovery in a second process. Stereo output, narration timing and
lid-close recovery still need confirmation on hardware.

Compare the CIA against `SHA256SUMS.txt`. See `LICENSE` for the port and `THIRD_PARTY.md`
for credits and notices. Original game by FERRY (Nopanamaman). 感谢 Gemini Neon。
