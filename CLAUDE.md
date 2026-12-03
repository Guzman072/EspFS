@AGENTS.md

# Claude 專用

- 規則一律以 `AGENTS.md` 為準（唯一規則檔；規則 9–12 的編號與意思不變）。本檔只放 Claude 專用內容。
- 規則 1–8（模型、代理、context 與交接）是使用者的全域工作原則，在 `~/.claude/CLAUDE.md`，不在本 repo。
- Claude 的記憶與 `/handoff` 筆記 Codex 看不到；交接內容一律寫進 `PROJECT.md`（`AGENTS.md` 規則 24）。
- ECC 工作流程（外掛 `ecc@ecc`）：建議使用，不強制（與 `~/projects/CLAUDE.md`「使用 ECC」一致）。可用 `/plan` 列步驟與風險、`/code-review`（C++ 用 `/cpp-review`）審查、`/security-scan` 做提交前檢查；TDD 是建議。**開 PR 前跑規則 31 的三組測試並通過仍是必要**。環境沒有安裝 ECC 時略過這些指令。
