# EspFS 4 個 commit 審查（EE，只讀）

- 審查者：EE（嵌入式負責人）
- 日期：2026-11-23（台北時間 UTC+8）
- 範圍：`Guzman072/EspFS` main 的 `19417af`、`2f0edda`、`74b4755`、`eaa7487`
- 依據：本機只讀副本 `/workspace/shared/EspFS-repo`。沒有 commit、push、開分支，也沒有改動任何檔案。
- 對照：`/workspace/projects/band-saw-stop/embedded/EspFS_RS485_ZLAC8015D_接線核對.md`（下稱「接線核對」）
- 標記：**OBSERVED** 是直接在程式碼、log 或文件看到的；**INFERRED** 是從程式碼推論，沒有實機證據；**UNVERIFIED** 是作者宣稱或依賴的前提，但 repo 內沒有證據。
- 馬達控制安全由 Safety 審查。本文只標出明顯需要 Safety 看的項目，**不建議任何通電或啟動馬達的動作**。

---

## 概要（逐 commit）

| commit | 內容 | 規模 | EE 摘要 |
|---|---|---|---|
| `19417af` | Phase 1：i-BUS 接收（`phase1-ibus`）。Phase 2：唯讀 Modbus RTU master（`phase2-modbus/lib/modbus_ro`），有 native 單元測試 | 43 檔，+2999 | 分層清楚：frame、guard、transactor、poller、transport。FC 0x03 有三層防線：`guard.cpp:6`、`transport_serial2.cpp:34`，以及 `types.h:33` 的編譯期常數。CRC16 正確。UART2 明確指定 `Serial2.begin(115200, SERIAL_8N1, 16, 17)`（`transport_serial2.cpp:15`）。Slave ID 先試 1 再試 4（`poller.h:17`）。 |
| `2f0edda` | Phase 3：遙控油門控制速度模式（`phase3-drive`）。有寫入白名單、黑名單和 failsafe FSM，分 dryrun 與 live 兩種環境，並附 3 份 live log | 37 檔，+7164（其中 log 3435 行） | 共 4 種寫入幀，全部限 Slave ID 1：`200Dh`＝3、`200Eh`∈{05,06,07,08}、`2000h`＝200–1000、`2088h` 起 2 個（同時寫 2088h／2089h），值在 ±limitRaw 內。FSM 有 7 個狀態，故障一律進 LATCHED。**通訊與當機時的停機只靠驅動器 2000h 掉線保護，而這項保護沒有實測**（見風險 H1–H4）。 |
| `74b4755` | 文件：`PROJECT.md`（411 行）、`AGENTS.md`、`CLAUDE.md` | 3 檔，+463 | 交接資訊完整。但文件引用的 `docs/*.pdf` 手冊不在 repo 裡（`ls docs` 找不到這個目錄）。`CLAUDE.md` 還依賴 repo 外的 `../CLAUDE.md`。 |
| `eaa7487` | 雜項：根目錄 `.gitignore`（`.pio/`、`graphify-out/`）、標註 4 份已遺失的 log、`AGENTS.md` 指向 graph report | 4 檔，+7/−4 | 誠實標出 log 遺失，但 **T2 與 T1 的佐證 log（共 4 份）都不在 repo**。`AGENTS.md` 指向的 `graphify-out/GRAPH_REPORT.md` 被 gitignore 排除，其他 clone 看不到這個檔案。 |

### 與「接線核對」的對照結果

| 項目 | 結果 | 證據 |
|---|---|---|
| UART2 腳位是否明確傳入 | **是**：`Serial2.begin(115200, SERIAL_8N1, 16, 17)`，RX＝16、TX＝17 | OBSERVED `phase2-modbus/lib/modbus_ro/transport_serial2.cpp:15` |
| platform／core 版本 | `espressif32@6.10.0` → **Arduino core 2.0.17（ESP-IDF 4.4.7）**，不是 3.x。在 2.x 中 UART2 預設就是 16/17，而且程式明確指定了腳位，所以不會落到 3.x 預設的 RX4／TX25 | OBSERVED `phase1-ibus/platformio.ini:2`、`phase2-modbus/platformio.ini:19,27`、`phase3-drive/platformio.ini:39,55`。版本對應見 platform-espressif32 v6.10.0 release notes（"Arduino - v2.0.17 (based on IDF v4.4.7)"） |
| TX/RX 接法 | 文件記載為交叉接：模組 TXD→GPIO16、模組 RXD→GPIO17，與接線核對 Q1 的建議一致。A6 實測可以通訊，RTT 3–5 ms | OBSERVED `PROJECT.md:96-97`、`phase2-modbus/DESIGN.md:22`。log 的 RTT 分布：3 ms 9 筆、4 ms 344 筆、5 ms 193 筆 |
| Slave ID 1 或 4 | Phase 2 探測順序是 1 再 4。Phase 3 只允許 1（A6 實測讀 2001h） | OBSERVED `poller.h:17`、`drive_config.h:5`、`write_guard.cpp:23` |
| 115200 8N1 | 是 | OBSERVED `transport_serial2.cpp:15` |
| 唯讀階段只用 FC 0x03 | 是，有三層防線，另有靜態測試（`test_static.cpp`）與 0x00–0xFF 全功能碼測試 | OBSERVED `guard.cpp:6`、`transport_serial2.cpp:34`、`test_write_guard.cpp`（`test_all_256_function_codes`） |
| Phase 3 寫入哪些暫存器 | `200Dh`＝3（速度模式）、`200Eh`＝0x05 急停／0x06 清故障（白名單內，但 FSM 不會送）／0x07 停止／0x08 使能、`2000h`＝200–1000 ms、`2088h`＋`2089h`（FC 0x10，數量 2）。黑名單：2031h、2061h、2010h、2009h、2001h、2002h、2030h–207Ah。不存檔（不寫 2010h） | OBSERVED `write_rules.h:5-14`、`write_rules.cpp:4-17`、`write_guard.cpp:37-59`、`drive_frame_check.cpp:3-16` |
| CRC16 | 正確：初值 0xFFFF、反射多項式 0xA001、低位元組在前。我用 Python 獨立重算，log 裡的幀全部吻合：`01 03 20 A0 00 01 8F E8`、`01 06 20 0E 00 07 A2 0B`、`01 10 20 88 00 02 04 00 00 00 00 63 A8`、`01 06 20 00 01 F4 82 1D` | OBSERVED `crc16.cpp:3-13`、`frame.cpp:9,31-32`、`write_frame.cpp:8-12` |
| 3.5 字元靜默 | 送出前先 `delay(2)`（`transactor.cpp:32`），再由 `waitQuiet()` 確認連續 2 ms 沒有位元組（`transport_serial2.cpp:9,19-30`）。回應結束判定是 2 ms 沒有新位元組（`transactor.h:12`，用 `millis()` 解析）。在 115200 下 t3.5≈0.30 ms；規格允許 19200 以上固定用 1.75 ms，2 ms 符合 | OBSERVED |
| 回應逾時與重試 | 逾時 100 ms，重試間隔 20 ms。讀取最多 3 次（Phase 3 ARMED 中改為 2 次），寫入 2 次，緊急序列 1 次。連續 3 次失敗會 LATCHED，REJECTED_* 和 TX_FAIL 則立即 LATCHED | OBSERVED `transactor.h:10-15`、`drive_config.h:32`、`drive_link.cpp:112`、`transactor.cpp:69-80` |
| RS485 方向控制 | 模組是自動流向（MAX13487EESA，使用者提供的型號），沒有 DE 腳，程式也沒有 DE 控制 | OBSERVED `PROJECT.md` 第 2 節硬體表 |
| 回音處理 | 只有收到的位元組與請求完全相同時才丟棄（讀取和 FC 0x10 會做）。FC 0x06 的正常回應本來就等於回音，無法區分，作者已記錄為已知限制 | OBSERVED `transactor.cpp:46-47`、`phase3-drive/DESIGN.md:50` |
| 緩衝區溢位 | RX 緩衝 64 B，有邊界檢查（`transactor.cpp:45`）。Serial2 RX 緩衝設為 256（`transport_serial2.cpp:14`）。parse 會檢查 byteCount 與總長（`frame.cpp:54-57`） | OBSERVED |
| FSM | Phase 2：BOOT→PROBE→POLLING→LATCHED。Phase 3：BOOT→DISARMED→ARMING→ARMED→DISARMING→DISARMED，或 FAULT_STOP→LATCHED | OBSERVED `poller.cpp:101-115`、`drive_fsm.cpp:149-159` |
| 遙控斷訊 failsafe | 250 ms 沒有新 i-BUS 封包就判為 STALE，FSM 接著做 DISARMING（2088h＝0,0 → 200Eh＝0x07）。遙控器關機時，**接收器仍會持續送舊值**，這時要靠接收器 failsafe 把 SWA 拉到 1700 以下 | OBSERVED `ibus_remote.h:21-23`、`drive_fsm.cpp:352`、`PROJECT.md:263` |
| 驅動器 2000h 通訊逾時 | 開機時若 2000h 為 0 或大於 1000，就寫 500 ms 並讀回確認。log 顯示**每次上電 2000h 都是 0**（接線核對引用的文件寫預設 1000 ms，實機與文件不符） | OBSERVED `drive_fsm.cpp:212-225`；log `154855.log:44,54-55`、`160036.log:32,42-43`、`162402.log:25,35-36` |
| watchdog | 程式沒有任何 task WDT 或硬體 WDT 設定 | OBSERVED（整個 repo 都 grep 不到 `wdt`／`esp_task_wdt`） |
| 阻塞延遲 | 全部是同步阻塞式：`delay(2)`、2 ms 忙等、`Serial2.flush()`、輪詢中 `delay(1)`。正常的 ARMED 週期約 20 ms（1 寫＋2 讀，每筆 RTT 3–5 ms 加上靜默時間），控制週期 50 ms。**log 中 C 行間隔全部剛好 50 ms**（3 份 log 的 min、avg、max 都是 50） | OBSERVED（log 統計） |
| ISR 安全 | 沒有自訂 ISR。IBusBM 用 `IBUSBM_NOTIMER`，在 loop 內輪詢 | OBSERVED `phase1-ibus/src/main.cpp:24`、`ibus_remote.h:9` |
| 速度整數溢位與正負號 | `rpmToRaw` 先夾在 int16 範圍內（`speed.cpp:6-11`），再夾在 ±limitRaw 內（`drive_fsm.cpp:361-366`）。builder（`write_frame.cpp:50`）與 guard（`write_guard.cpp:57`）也各檢查一次。讀回值用 int16 轉換並乘以 sign，不會溢位（`drive_link.h:14`）。`millis()` 差值用無號減法，回捲安全 | OBSERVED |
| 速率限制 | 斜坡每秒 60 r/min，即每 50 ms 3 r/min（`drive_config.h:13`、`speed.cpp:27-38`），log 中 0→90 約 1.5 s。上限 90 r/min，編譯期 static_assert 限制在 100 以下 | OBSERVED |

---

## (1) 可優化處

### 架構
1. **共用函式庫的唯讀邊界變模糊了。** `modbus_ro`（Phase 2 唯讀庫）現在有 Phase 3 的寫入路徑：`guard.cpp:27-28` 會依功能碼分流到 `writeDrive`，`transport_serial2.cpp:47-64` 在 `DRIVE_LIVE` 下編入寫入函式，`types.h:26-29` 也多了 Phase 3 的狀態碼。目前有 base `writeDrive` 預設回 0（`transport.h:18-22`）和靜態測試兜住。建議把寫入 transport 拆成 `phase3-drive/lib` 裡的子類別（例如 `Serial2DriveTransport : Serial2Transport`），讓 `modbus_ro` 在原始碼層級維持純唯讀。
2. **「驅動器安全前提」只在 BOOT 檢查一次。** 2000h、2022h、2008h 只在 `doBoot()` 讀取（`drive_fsm.cpp:189-225`），每次 ARMING 前沒有重新確認（`drive_fsm.cpp:270-319` 只讀 20A5h 和 20A2h）。建議抽出 `verifyDriverPreconditions()`，在每次 ARMING 前執行，至少要讀 2000h（見風險 H1）。
3. **開機沒有安全收斂。** ESP32 開機時不送停止序列（`drive_fsm.cpp:181` 的註解寫「還沒使能過，不必送停止指令」）。建議由使用者和 Safety 決定是否在 BOOT 探測成功後先送 `2088h=0,0` 再送 `200Eh=0x07`。這是寫入動作，要經使用者確認（見風險 H3）。
4. **`limitRawFor()` 用編譯期常數 `kSpeedLimitRpm`**（`speed.cpp:13`），但 FSM 其他地方用 `cfg_.speedLimitRpm`（`drive_fsm.cpp:210,357,395`）。目前兩者相同，以後若要測試其他上限會不一致。建議改成 `limitRawFor(d, cfg_.speedLimitRpm)`。

### UART2／RS485 時序
5. `waitQuiet()` 是 2 ms 的忙等迴圈，沒有讓出 CPU（`transport_serial2.cpp:19-30`），前面還有一次 `delay(2)`（`transactor.cpp:32`），每筆交易大約多花 4 ms 的固定成本。一個 ARMED 週期有 3 筆交易，約 12 ms。目前週期餘裕夠，但可以合併成一次「已靜默 ≥1.75 ms」的判斷，靜默起點用 `micros()` 記錄最後一個 RX 位元組的時間。
6. 回應結束判定用 `millis()` 解析度（`transactor.cpp:44,53`），實際門檻在 1–2 ms 之間浮動。建議改用 `micros()`，或使用 arduino-esp32 的 `Serial2.setRxTimeout()`／`onReceive` 的 RX timeout。後者在 2.0.17 是否可用：**待確認**。
7. 回音偵測：MAX13487E 是自動流向晶片，理論上收發互斥，A6 也沒有看到回音（`DESIGN.md:50`）。不過 `expectedLength()` 遇到回音的第 2 個位元組＝0x03 時，會把它當成正常回應長度 5+2N。N＝1 時長度是 7，比回音的 8 短，可能在收到第 7 個位元組時就提早結束並回 CRC_ERR（INFERRED，`transactor.cpp:8-13,49-50`）。目前沒有回音，所以不影響。如果以後換模組，建議先比對回音前綴，再判斷長度。
8. MAX13487EESA 以 3.3V 供電，超出規格（4.75–5.25 V）。作者已記錄，A6 可以通訊（`PROJECT.md:372`）。建議改成 5V 供電，並在模組 TXD 到 GPIO16 之間加電平轉換或 10k/20k 分壓（與接線核對 Q2 一致）。是否改線要經使用者決定。

### Modbus 逾時與重試
9. ARMED 週期的最壞時間要做成預算檢查。我依程式推算（INFERRED）：寫入失敗 1 次再成功約 125 ms，兩筆讀取各失敗 1 次再成功各約 125 ms，所以兩次 2088h 保活寫入之間最長約 300–400 ms，2000h＝500 ms 的餘裕不大（DESIGN 自己估最壞 340 ms，`DESIGN.md:90,105`）。建議 ARMED 中的讀取不重試，或把讀取改成每 N 個週期做一次，並在 native 測試加入「mock 延遲下的保活間隔上限」斷言。
10. Phase 2 的 `failures_` 是跨區塊累計（`transactor.cpp:78-79`），不同暫存器區塊的失敗會累加成同一個 LATCHED。目前行為偏保守，可以接受。log 原因欄建議加上區塊位址，方便除錯。
11. 寫入回應核對：FC 0x10 只比對前 6 個位元組，並驗 CRC（`drive_link.cpp:31`），這符合規格。FC 0x06 比對整個回音（`drive_link.cpp:29`），沒有問題。

### CRC
12. 實作正確，不必修改。可以考慮改用 256 項查表版，每位元組省約 8 次迴圈。以 115200、13 B 幀來看沒有必要，屬於低優先。

### FSM
13. 只看 frame age 偵測遙控斷訊。`values_unchanged_ms` 目前只記錄（`failsafe_monitor.cpp:57-62`）、不做判斷。log 裡收訊正常時也出現 `values_unchanged_ms=29374`，代表單靠「數值不變」會誤判，不能直接當 failsafe。建議主要保護仍放在接收器 failsafe 設定（SWA→1000、油門→1500），並把這個設定寫進 PROJECT.md 的上電前檢查表，每次重新對頻後都要重驗（見風險 H2）。
14. 通道值沒有合理範圍檢查，例如超出 900–2100 時應視為無效。目前 `throttleToRpm` 會夾到 ±500（`speed.cpp:18-20`）。IBusBM 有 checksum，風險低，但建議值異常時直接 DISARM，不要把值夾到最大。
15. 3.0 A 轉矩門檻目前只顯示（`drive_config.h:44`），是否改為強制停機由 Safety 與使用者決定（`PROJECT.md:18`）。

### PlatformIO 設定
16. **`live` 環境把 `-DFAILSAFE_VERIFIED=1` 和通道直接 commit 進 `platformio.ini`**（`phase3-drive/platformio.ini:61-66`），`config.h:24-26` 的編譯期門檻因此失效：任何 clone 都能直接編出 live。建議把這兩個旗標移到本機 `PLATFORMIO_BUILD_FLAGS` 環境變數，或放進 gitignore 的 `platformio_override.ini`（見風險 M1）。
17. `live` 環境沒有 `monitor_filters = log2file`（`platformio.ini:53-59`，`dryrun` 在第 43 行有設），live 實測證據容易遺失。
18. platform 有釘版本（`espressif32@6.10.0` → Arduino 2.0.17，2.x 已停止支援），`IBusBM@1.1.4` 也有釘。native 的 Unity 沒有釘（由 pio 自動抓 `^2.6.1`）。ESP32 環境沒有 `-Wall -Wextra`。建議在 ESP32 env 加上 `build_flags = -Wall -Wextra`，並在 native env 用 `lib_deps = throwtheswitch/Unity@2.6.1` 釘住版本。
19. 文件引用的 `docs/V4_RS485.pdf`、`docs/V4_驅動器手冊.pdf` 不在 repo（`AGENTS.md` 交接段、`PROJECT.md` 手冊來源段）。建議 commit 進 repo，或至少記錄來源 URL 和 sha256。

### 測試覆蓋
20. 測試有 236 個 `RUN_TEST`／`TEST_CASE` 呼叫（grep 計數），涵蓋 guard、CRC、frame、FSM、白名單和靜態規則，品質好。缺口如下：
    - `transport_serial2.cpp` 只在 `ARDUINO` 下編譯，**native 覆蓋率是 0**，時序邏輯（waitQuiet、flush）沒有測試。
    - `src/ibus_remote.h`（STALE 判斷和 cnt_rec 回捲）沒有 native 測試。Phase 3 只用 fake remote。
    - 缺少以下情境測試：「驅動器在 DISARMED 中重新上電（2000h 回到 0）後再解鎖」「ESP32 在 ARMED 中重開」「mock 延遲下保活間隔 ≤ 2000h」「回音存在時 N＝1 讀取」。
    - 沒有 CI。建議加 GitHub Actions，跑 `pio test -e native` 和 `-e native_dryrun`。這是變更 repo 的動作，要經使用者同意。
    - native 測試實跑結果：116／111／89 全部通過，詳見「使用的方法與工具」。

---

## (2) 風險（依嚴重度排序）

> Critical：目前沒有判定為 Critical 的項目。前提是驅動器 2000h＝500 ms 掉線保護真的有效，但這一點**未實測**（H4）。如果之後實測發現 2000h 沒有作用，H1–H3 都要升級為 Critical。

### High
- **H1｜驅動器重新上電後，2000h 會回到 0，ESP32 不會重寫就能再次解鎖。** INFERRED（程式）＋ OBSERVED（log 顯示上電時 2000h＝0）。
  - `drive_fsm.cpp:212-225` 只在 `doBoot()` 檢查並寫入 2000h。`doDisarmed()`（`drive_fsm.cpp:249-320`）解鎖前只讀 20A5h 和 20A2h。
  - log `154855.log:44`、`160036.log:32`、`162402.log:25` 都顯示上電時 `2000=0000`，表示這個值不會保存（設計上也不寫 2010h）。
  - 情境：ESP32 一直由 USB 供電，驅動器卻被拔插 XT60 或欠壓重啟，而且發生在 DISARMED 中（ARMED 中會因讀取失敗進 FAULT）。這時 SWA 關後再開就能 ARMED，但驅動器已經沒有掉線保護。AGENTS.md 規定故障後要重插 XT60 並重啟 ESP32，但這只是流程規定，程式沒有強制。
- **H2｜遙控器關機時的停機依賴接收器 failsafe 設定，而且 T2 佐證 log 不在 repo。** OBSERVED（文件）／UNVERIFIED（實測）。
  - `PROJECT.md:263` 寫明遙控器關機後接收器「仍持續送舊值」，此時 i-BUS 不會進 STALE（`ibus_remote.h:21-23` 只看封包有沒有到）。能停機只是因為接收器 failsafe 把 SWA 拉到 1700 以下（`drive_fsm.cpp:351-352`）。
  - 如果重新對頻或重設後 failsafe 設定遺失，遙控器關機後馬達會**持續維持最後的油門**。
  - 佐證 T2 (a)(b) 的 `device-monitor-261123-144822.log`、`-150455.log` 已遺失，沒有提交（`PROJECT.md:272`、`DESIGN.md` T2 段、`eaa7487`）。repo 內 3 份 log 的 `# T2 stale_seen` 全是 0，沒有任何一行 `T2 STALE observed`。
  - (a) 量到的反應時間上限是 1.05 s，比門檻 1 s 長（`PROJECT.md:276`），而且是在 30 r/min 下測的。90 r/min 下的停止延遲**未測**（`PROJECT.md:15`）。→ **請 Safety 看。**
- **H3｜ESP32 重開或當機時，程式不送停止，也沒有 watchdog，只能靠 2000h。** OBSERVED（程式）／INFERRED（後果）。
  - 開機時不送 0x07 或 0,0（`drive_fsm.cpp:181-187`）。repo 沒有任何 WDT 設定。Arduino 2.0.17 預設沒有開 loopTask WDT（INFERRED）。
  - 如果 ESP32 在 ARMED 中卡住或重開（例如 USB 供電掉電或 brownout），驅動器會維持最後一筆速度，直到 2000h 逾時。重開後的 BOOT 約 531 ms 才開始送讀取（log `S,531,BOOT`）。讀取能不能重置驅動器的 2000h 計時：**查不到**。
  - `doFault` 的緊急序列只嘗試一次（`drive_fsm.cpp:425-430`），通訊壞掉時同樣只能靠 2000h。
- **H4｜驅動器 2000h 掉線保護的實際行為沒有實測。** UNVERIFIED。
  - `PROJECT.md:16` 自己列為「掉線時驅動器是否依 2000h 真的停止，未實測」。逾時後驅動器做什麼（減速停止、自由滑行或報警），接線核對時就**查不到**。H1、H3 和所有通訊故障的最後一道防線都是它。→ **請 Safety 看**，由 Safety 決定驗證條件。EE 不建議自行通電驗證。

### Medium
- **M1｜live 的編譯門檻被 commit 的旗標繞過。** OBSERVED `phase3-drive/platformio.ini:61-66`（`-DFAILSAFE_VERIFIED=1`、`THROTTLE_CH=1`、`ARM_CH=6`），對應 `src/config.h:24-26`。燒錄 live 仍要使用者確認，但這只是流程管控，程式和建置都不再擋。
- **M2｜ARMED 保活時間餘裕偏小。** INFERRED `transactor.h:10-15`、`drive_fsm.cpp:375-394`、`DESIGN.md:90,105`。重試情況下，兩次 2088h 寫入間隔可能達 300–400 ms，2000h 是 500 ms。重試期間 `remote_.poll()` 也不會被呼叫（`drive_fsm.cpp:150` 每個 step 只呼叫一次）。Serial1 預設 RX 緩衝 256 B 約等於 55 ms 的 i-BUS 資料，長時間阻塞會丟封包，可能誤判 STALE。這個誤判偏向安全方向，但也表示 STALE 偵測會延後。
- **M3｜RS485 模組以 3.3V 供電超出規格，馬達運轉時的抗干擾能力沒有驗證。** OBSERVED `PROJECT.md:372`、`phase2-modbus/DESIGN.md:195`。通訊錯誤大多會進 FAULT（偏安全方向），但緊急序列也可能一起失敗，這時又回到 H4 的依賴。
- **M4｜FC 0x06 的回應和回音無法區分。** OBSERVED `transactor.cpp:46-47`、`drive_link.cpp:29`、`DESIGN.md:50`（作者有記錄）。ARMING 後讀 20A2h 確認使能（`drive_fsm.cpp:336-341`）和 2000h 讀回（`drive_fsm.cpp:221-222`）有補強，但 `200Eh=0x07`（DISARM）和 `0x05`（FAULT）**寫完後不讀回**，只能從回應判斷是否成功（`drive_fsm.cpp:405-408,428`）。
- **M5｜證據與參考資料不完整。** OBSERVED `eaa7487`：4 份引用的 log 不在 repo。`docs/` 手冊不在 repo。`graphify-out/` 被 gitignore（`.gitignore:2`），但 `AGENTS.md` 指向它。live 環境沒有 log2file（`platformio.ini:53-59`）。
- **M6｜電源路徑（給 Safety）。** OBSERVED `PROJECT.md:83,87,398-399`：沒有保險絲，也沒有 DC 開關，緊急斷電要靠手拔 XT60。驅動器峰值 30 A。dc_voltage 讀到 27.83 V，高於 6S 滿電的 25.2 V，原因不明，也還沒用電表量過。馬達額定 24 V。
- **M7｜轉矩上限只顯示、不強制。** OBSERVED `drive_config.h:44`、`PROJECT.md:18`。

### Low
- **L1** `limitRawFor()` 用常數，沒有用 cfg（`speed.cpp:13`，對照 `drive_fsm.cpp:241`）。OBSERVED。
- **L2** 通道值沒有範圍檢查，異常值會被夾到最大速（`speed.cpp:17-25`）。OBSERVED。觸發機率低，因為有 IBusBM checksum（INFERRED）。
- **L3** `modbus_ro` 唯讀庫含有寫入路徑（`guard.cpp:27-28`、`transport_serial2.cpp:47-64`）。OBSERVED。目前有靜態測試兜住。
- **L4** 回應結束判定用 `millis()`，解析度 1 ms（`transactor.cpp:53`）。`waitQuiet` 是忙等（`transport_serial2.cpp:19-30`）。OBSERVED。功能正確。
- **L5** 回音存在且 N＝1 時，可能提早結束接收（`transactor.cpp:8-13,49-50`）。INFERRED。現在的模組沒有回音，所以不會觸發。
- **L6** Arduino core 2.0.17 已停止支援（platform 6.10.0）。ESP32 env 沒有 `-Wall`，Unity 沒有釘版本。OBSERVED（platformio.ini）。
- **L7** 位置暫存器的 32 位元組合方式（高字在前）是暫定（`registers.cpp:66-71`）。OBSERVED。目前沒有用在控制。

---

## (3) 下一步建議（只列工作與決策，不含通電或啟動馬達）

1. **使用者／Safety 決策（優先）：**
   - (a) 是否要求每次 ARMING 前重讀 2000h，若為 0 就禁止解鎖或重寫（H1）。
   - (b) 是否在 BOOT 探測成功後先送 `2088h=0,0` 和 `200Eh=0x07` 收斂狀態（H3，屬寫入動作）。
   - (c) 是否加 ESP32 task WDT，以及 WDT 觸發後的行為（H3）。
   - (d) 2000h 掉線保護與 90 r/min 停止延遲的驗證條件由 Safety 訂定（H2、H4）。EE 不建議自行上電驗證。
2. **程式工作單（經 PM 派工，依 coding-tool-router 用 claude 或 codex CLI，走 daily branch 開 PR，不進 main）：**
   - 抽出 `verifyDriverPreconditions()`，在每次 ARMING 前執行，並補 native 測試「驅動器在 DISARMED 中重新上電」。
   - 移除 commit 進去的 `FAILSAFE_VERIFIED` 和通道旗標，改用本機 override（M1）。
   - 補上 live 的 `log2file`。
   - ARMED 時序預算：ARMED 中的讀取不重試，並在 native 加「保活間隔 ≤ 2000h − 餘裕」的斷言（M2）。
   - 寫入 transport 移到 `phase3-drive/lib`（L3），`limitRawFor` 改傳 cfg（L1），通道值超範圍時直接 DISARM（L2）。
   - 加 GitHub Actions 跑 native 測試（要使用者同意）。
3. **文件：** 把 4 份遺失的 log 找回並提交，找不到就在 PROJECT.md 把 T1/T2 改標為「使用者回報，repo 無 log」。提交 `docs/` 手冊，或記錄來源與 sha256。把接收器 failsafe 設定（SWA→1000、油門→1500）寫進上電前檢查表。
4. **硬體（由使用者決定）：** RS485 模組改 5V 供電，並在 TXD→GPIO16 加電平轉換（M3）。電源路徑的保險絲和開關（M6）交給 Safety 評估。

---

## 使用的方法與工具

- **閱讀與統計（我自己做，只讀）：**
  - 用 `git log`、`git show --stat` 看 4 個 commit。
  - 逐檔讀 `phase1-ibus`、`phase2-modbus/lib/modbus_ro/*`、`phase3-drive/{src,lib/drive_ctl}/*`、三個 `platformio.ini`、`PROJECT.md`、`DESIGN.md`、`AGENTS.md`、`CLAUDE.md`。
  - 用 grep 和 awk 統計 3 份 log：C 行間隔、RTT 分布、狀態轉移、T2 行、2000h 讀寫。
  - 用 Python 獨立重算 Modbus CRC16，對照 log 裡的幀。
  - 用 WebSearch 確認 platform-espressif32 6.10.0 對應 Arduino 2.0.17。
  - 共用 repo 沒有任何寫入（`git status` 乾淨，見下）。
- **native 測試：** 依 coding-tool-router 用 **Codex CLI**（`codex exec`，已登入 ChatGPT）執行，在拋棄式副本 `/tmp/espfs-review`（不含 `.git`）裡跑，沒有用 Cursor。
  - 第 1 輪：Codex sandbox 擋網路，pip 安裝 platformio 失敗，原文：`ERROR: Could not find a version that satisfies the requirement platformio (from versions: none)`。這是我給的 sandbox 設定造成的，不是額度或登入問題。
  - 第 2 輪：開啟 sandbox 網路，platformio 安裝成功，但 box 沒有 g++，編譯失敗，原文：`sh: 1: g++: not found` / `Error 127`。
  - 我在 box 上用 `apt-get install g++` 補了編譯器（g++ 14.2.0）。
  - 第 3 輪：結果如下。
第 3 輪（2026-11-23 約 23:00 台北，Codex CLI 執行，我另外 grep log 摘要行核對過）：**全部通過，數字與 PROJECT.md 一致。**
    | 專案 | env | 結果（原文摘要行） |
    |---|---|---|
    | phase2-modbus | native | `116 test cases: 116 succeeded` |
    | phase3-drive | native | `111 test cases: 111 succeeded` |
    | phase3-drive | native_dryrun | `89 test cases: 89 succeeded` |
  - 編譯警告（-Wall -Wextra）：Codex 回報沒有警告。
  - gcov 行覆蓋率（Codex 統計 `lib/`）：Phase 2 native 427/434（98.4%）。Phase 3 native 802/1051（76.3%），native_dryrun 772/1026（75.2%）。Phase 3 偏低是因為沒有連結 Phase 2 的 loopback、master、poller，這部分不算缺口。`drive_fsm.cpp` 269/280、`drive_link.cpp` 91/100、`transactor.cpp` 65/68。`transport_serial2.cpp` 在三個環境都沒有可統計的行，native 覆蓋率為 0。Codex 也提醒，`.gcda` 可能混有前一輪失敗建置留下的計數，數字僅供參考。
  - log：`/tmp/pio-venv/rerun-*.log`（box 上的暫存檔）。
  - 沒有做：ESP32 環境（dryrun、live、loopback、main）的編譯，也沒有任何 upload 或 monitor。

## 需使用者確認事項

1. H1：每次 ARMING 前是否強制重讀 2000h，為 0 時禁止解鎖或重寫？
2. H3：BOOT 時是否主動送停止序列（屬寫入）？是否加 ESP32 watchdog？
3. H2、H4：2000h 掉線保護與 90 r/min 停止延遲的驗證方式和時機，由使用者和 Safety 決定（EE 不建議自行通電）。接收器 failsafe 設定是否列入每次上電前的檢查。
4. M1：是否把 `FAILSAFE_VERIFIED=1` 和通道旗標從 commit 的 `platformio.ini` 移除？
5. M5：4 份遺失的 T1/T2 log 是否還找得到？`docs/` 手冊是否要提交進 repo？
6. M3、M6：RS485 模組是否改 5V 並加電平轉換？電源路徑保險絲交給 Safety 評估。
7. 是否同意上面的程式工作單經 PM 派工（走 daily branch 開 PR，不進 main、不合併）？是否加 CI？
