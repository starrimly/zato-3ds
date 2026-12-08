# v1.0 历史文档归档说明（已废弃，仅作复盘基线）

本目录保存 `Z.A.T.O. 3DS` 初版阶段（v1.0–v1.3）的历史文档：

- `01_AUDIT_AND_RESEARCH.md`
- `02_ARCHITECTURE_AND_TASKBOOK.md`
- `03_DELIVERY_AND_AUDIT_REPORT.md`

## 废弃原因

在 2026-12-08 全仓法医级审计与社区实机反馈（老 3DS 拒启、吧友实测无声、Start 空框 16.5s / Settings 串台、下屏 AI 调试面板味）后，确认旧版文档与真实代码/产物已严重脱节：

1. **数字失真**：旧报告仍写 17,052 条指令与“仅译 17 句”，实际代码库已达 17,514 条指令与 **99.80% 汉化（11,951/11,975）**。
2. **承诺漂移**：旧任务书声明 `*.bcfnt`、`*.adp`、`单帧 < 8ms`、`极光雪夜 3 秒 Banner`、`字号设置` 等均与现行实现不符或未兑现。
3. **缺少门禁**：未覆盖 SMDH `new3ds` 锁、无 `dspfirm.cdc` 静音容错、老 3DS 64MB 内存预算、RomFS 完整性与自动化指标回写。

**当前唯一架构真相源请直接查阅**：[`../../V2_ARCHITECTURE_DECISION_PLAN.md`](../../V2_ARCHITECTURE_DECISION_PLAN.md)。
