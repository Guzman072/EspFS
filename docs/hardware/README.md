# docs/hardware 說明

本目錄放硬體相關的參考資料。PDF 與 PNG 只在本機、不提交（見根目錄 `.gitignore` 與 `docs/MANUALS.md`）。

| 檔案 | 說明 | 提交 |
|------|------|------|
| `JK2501_AI_connectivity.json` | JK2501（ESP32-S3）板子的連線資料 | 已提交 |
| `JK2501.pdf`、`JK2501_human_reference.pdf` | JK2501 板子文件 | 不提交（`*.pdf` 被忽略） |
| `ZLAC8015D_V4.2_wiring_overview.png` | ZLTECH ZLAC8015D V4.2 接線圖總覽，來源不確定、保守不提交；細節見 `docs/MANUALS.md` | 不提交（`*.png` 被忽略） |
| `FlySky_i6x_adapter.stl`（6,384 B） | FlySky FS-i6X 遙控器的電池改裝轉接支架，改用 Type-C 接桌機供電，可長期開機 | 不提交（使用者 2026-11-30 決定），見下 |

## FlySky_i6x_adapter.stl
- **用途**：FS-i6X 遙控器電池改裝的轉接支架；遙控器改由 Type-C 接桌機供電，可長期開機。
- **來源**：<https://v01d.dev/blog/powering_a_flysky_i6x_via_usb/>
- **狀態**：尚未納入專案，不是專案成品。檔案日期 2026-11-26。
- **提交**：使用者 2026-11-30 決定不提交，因此沒有查來源授權。若日後要提交，須先確認該來源的授權。
