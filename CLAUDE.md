@AGENTS.md

# Claude 專用

- 規則一律以 `AGENTS.md` 為準（唯一規則檔；規則 9–12 的編號與意思不變）。本檔只放 Claude 專用內容。
- 規則 1–8（模型、代理、context 與交接）是使用者的全域工作原則，在 `~/.claude/CLAUDE.md`，不在本 repo。規則 15、32 的內容與其他共同規範在 `~/.codex/AGENTS.md`，由 `~/.claude/CLAUDE.md` 匯入。
- Claude 的記憶與 `/handoff` 筆記 Codex 看不到；交接內容一律寫進 `PROJECT.md`（`AGENTS.md` 規則 24）。
- ECC 工作流程（外掛 `ecc@ecc`）：建議使用，不強制（使用者 2026-12-01 決定）。可用 `/plan` 列出步驟、風險與相依項目；變更完成後可用 `/code-review`（C++ 用 `/cpp-review`）審查；提交前可做安全檢查（`/security-scan`）。**開 PR 前跑測試並通過仍是必要**（`~/.codex/AGENTS.md` B-3；測試套件見 `AGENTS.md` 規則 31）。無人值守或環境沒有安裝 ECC 時略過這些指令。
