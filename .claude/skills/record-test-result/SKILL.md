---
name: record-test-result
description: 把 EspFS 的一次實機或桌測結果寫回 repo：提交 log 節錄、在 docs/TESTLOG.md 新增紀錄並註明來源、更新 PROJECT.md「現況與下一步」，走 docs 分支與 PR。
---

# record-test-result（EspFS；依據 `AGENTS.md` 規則 24、25、31）

## 步驟
1. `git status`；有未提交修改不要 stash 或丟棄，先回報。
2. 從最新 `main` 開 `docs/<日期>-<主題>` 分支（或使用者指定的分支）。**只改 docs 與 log，不改程式。**
3. 提交這次的 log：`phase3-drive/logs/device-monitor-<YYMMDD-HHMMSS>.log`（太大時只提交節錄，並寫明原始檔位置）。
4. `docs/TESTLOG.md` 依日期新增一筆：日期時間、板子與韌體（環境、分支、commit）、硬體狀態（例如懸空或著地）、步驟、結果數字、log 路徑與行號、**來源**（「使用者回報」或「已與 log 核對」，兩者都有就都寫）。
5. `PROJECT.md`：更新開頭「現況與下一步」與相關章節的日期與狀態；標示「待填」「待確認」的項目不得自行假設。新的使用者決定寫成「使用者決定（YYYY-MM-DD）：…」。
6. 依 `pr-flow` commit（`docs:` 開頭，署名代理）、push、開 PR，不 merge。

## 回報（規則 31）
改了哪些檔、測試數（只改文件時寫「未跑：只改文件」）、commit 與 push 分支、`PROJECT.md` 改了哪幾節、需要使用者確認的事。
