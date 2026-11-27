#include <unity.h>
#include <memory>
#include "test_support.h"
#include "write_guard.h"

using Frames = std::vector<std::string>;

static void expectPrefix(const Rig& g, size_t from, const Frames& want) {
    Frames got = describeAll(g.t.writes, from);
    TEST_ASSERT_TRUE_MESSAGE(got.size() >= want.size(), "送出的幀比預期少");
    for (size_t i = 0; i < want.size(); ++i) TEST_ASSERT_EQUAL_STRING(want[i].c_str(), got[i].c_str());
}
[[maybe_unused]] static size_t countFc(const Rig& g, uint8_t fc) {
    size_t n = 0;
    for (const auto& f : g.t.writes) if (f.size() >= 2 && f[1] == fc) ++n;
    return n;
}
static std::unique_ptr<Rig> armedRig(FakeDriver drv = FakeDriver()) {
    std::unique_ptr<Rig> g(new Rig());
    g->d = drv;
    g->bootOnly();
    g->unlockViaSwitch();
    return g;
}

// ===================== BOOT =====================
static void test_boot_sequence_and_state() {
    Rig g;
    g.bootOnly();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.fsm.enabled());
    TEST_ASSERT_EQUAL_INT(1, g.fsm.resolution());
    TEST_ASSERT_EQUAL_INT16(100, g.fsm.limitRaw());
    TEST_ASSERT_EQUAL_CHAR('#', g.log.lines[0][0]);
    TEST_ASSERT_TRUE(g.log.has("S,0,BOOT"));
    TEST_ASSERT_TRUE(g.log.has(",DISARMED"));
    // 預檢：只探測 ID 1，然後讀各設定暫存器；2000h＝1000 在 200–1000 內，不寫入
    expectPrefix(g, 0, {"R20A0x1", "R2022x1", "R2008x1", "R2000x1", "R200Fx1", "R2007x1", "R2011x1", "R2023x1", "R20A5x2", "R20A2x1"});
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    TEST_ASSERT_TRUE(g.log.has("speed_resolution,1,div"));
}
static void test_boot_probes_only_slave_1() {
    Rig g;
    g.d.dropAll = true;
    g.bootOnly();
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::PROBE_FAIL, g.fsm.faultReason());
    for (const auto& f : g.t.writes) TEST_ASSERT_EQUAL_UINT8(1, f[0]);
    TEST_ASSERT_EQUAL_UINT32(3, g.t.writes.size());
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());  // 還沒使能過，不送停止指令
    TEST_ASSERT_TRUE(g.log.has("# LATCHED reason=PROBE_FAIL"));
}
static void test_boot_probe_recovers_from_first_timeout_before_boot_stop() {
    Rig g(Rig::strictConfig());
    g.r.ch[kArm] = 2000;
    g.t.responder = [&g](const std::vector<uint8_t>& frame) {
        if (g.t.writes.size() == 1) return ScriptedReply{{}, 0};
        return g.d.handle(frame);
    };
    g.bootOnly();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::NONE, g.fsm.faultReason());
    TEST_ASSERT_TRUE(g.fsm.enabled());
    const int timeout = g.log.indexOf(",03,20A0,1,TIMEOUT,1,");
    const int second = g.log.indexOf("# PROBE attempt 2/3");
    const int success = g.log.indexOf(",03,20A0,1,OK,1,");
    TEST_ASSERT_TRUE(timeout >= 0 && timeout < second && second < success);
#ifdef DRIVE_DRYRUN
    expectPrefix(g, 0, {"R20A0x1", "R20A0x1", "R20A2x1"});
    TEST_ASSERT_TRUE(g.log.indexOf("# DRY W") > success);
    TEST_ASSERT_TRUE(g.t.driveWrites.empty());
#else
    expectPrefix(g, 0, {"R20A0x1", "R20A0x1", "S2088=0,0", "W200E=0007", "R20A2x1"});
#endif
    TEST_ASSERT_TRUE(g.log.has("# BOOT STOP confirmed"));
    g.run(700);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: SWA already on"));
}
static void test_boot_probe_timeout_logs_each_attempt_and_respects_budget() {
    Rig g(Rig::strictConfig());
    g.r.ch[kArm] = 2000;
    std::vector<uint32_t> attemptsAt;
    g.t.responder = [&](const std::vector<uint8_t>&) {
        // 模擬每次發送花掉 100 ms 等線路靜默，加 1 ms 傳輸時間。
        g.t.delayMs(101);
        attemptsAt.push_back(g.t.now);
        return ScriptedReply{{}, 0};
    };
    g.bootOnly();
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::PROBE_FAIL, g.fsm.faultReason());
    TEST_ASSERT_EQUAL_UINT32(3, attemptsAt.size());
    TEST_ASSERT_TRUE(attemptsAt[0] >= 500 + 101);
    for (size_t i = 1; i < attemptsAt.size(); ++i) {
        TEST_ASSERT_TRUE(attemptsAt[i] - attemptsAt[i - 1] >= kResponseTimeoutMs + 500 + 101);
    }
    TEST_ASSERT_TRUE(g.t.now <= 2500);
    TEST_ASSERT_EQUAL_INT(3, g.log.count(",03,20A0,1,TIMEOUT,1,"));
    TEST_ASSERT_TRUE(g.log.has("# LATCHED reason=PROBE_FAIL detail=0x1"));
    TEST_ASSERT_FALSE(g.log.has(",ARMING"));
    TEST_ASSERT_FALSE(g.log.has("# DRY W"));
    TEST_ASSERT_TRUE(g.t.driveWrites.empty());
    expectPrefix(g, 0, {"R20A0x1", "R20A0x1", "R20A0x1"});
    g.run(700);
    TEST_ASSERT_EQUAL_UINT32(3, g.t.writes.size());
}
static void test_boot_probe_tx_failure_latches_without_retry() {
    Rig g(Rig::strictConfig());
    g.t.refuse = true;
    g.bootOnly();
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::PROBE_FAIL, g.fsm.faultReason());
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# PROBE attempt"));
    TEST_ASSERT_TRUE(g.log.has(",03,20A0,1,TX_FAIL,1,"));
    TEST_ASSERT_TRUE(g.t.driveWrites.empty());
}
[[maybe_unused]] static void test_boot_writes_500_when_2000h_is_zero_or_too_large() {
    for (uint16_t initial : {0, 1001, 5000, 32000}) {
        Rig g;
        g.d.regs[0x2000] = initial;
        g.bootOnly();
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_TRUE(g.fsm.enabled());
        TEST_ASSERT_TRUE(g.sawFrame("W2000=01F4"));
        TEST_ASSERT_EQUAL_HEX16(500, g.d.regs[0x2000]);
        TEST_ASSERT_FALSE(g.sawFrame("W2010=0001"));  // 不存檔
        TEST_ASSERT_EQUAL_UINT32(1, g.t.driveWrites.size());
    }
}
static void test_boot_leaves_2000h_alone_when_in_range() {
    for (uint16_t initial : {200, 500, 1000}) {
        Rig g;
        g.d.regs[0x2000] = initial;
        g.bootOnly();
        TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
        TEST_ASSERT_EQUAL_HEX16(initial, g.d.regs[0x2000]);
    }
}
static void test_boot_disables_on_bad_2022h() {
    for (uint16_t v : {0, 11, 255}) {
        Rig g;
        g.d.regs[0x2022] = v;
        g.bootOnly();
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_FALSE(g.fsm.enabled());
        TEST_ASSERT_TRUE(g.log.has("# DISABLED reason=2022h out of range"));
        g.unlockViaSwitch();
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    }
}
static void test_boot_disables_when_2022h_unreadable() {
    Rig g;
    g.d.dropReadAddrs = {0x2022};
    g.bootOnly();
    TEST_ASSERT_FALSE(g.fsm.enabled());
    TEST_ASSERT_TRUE(g.log.has("# DISABLED reason=read 2022 failed: TIMEOUT"));
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
}
static void test_boot_disables_when_2008h_below_limit() {
    Rig g;
    g.d.regs[0x2008] = 99;
    g.bootOnly();
    TEST_ASSERT_FALSE(g.fsm.enabled());
    TEST_ASSERT_TRUE(g.log.has("speed limit above 2008h"));
}
static void test_boot_resolution_A() {
    Rig g;
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    TEST_ASSERT_EQUAL_INT(10, g.fsm.resolution());
    TEST_ASSERT_EQUAL_INT16(1000, g.fsm.limitRaw());
}
static void test_unset_channels_never_arm() {
    FsmConfig c = Rig::defaultConfig();
    c.throttleCh = -1;
    c.armCh = -1;
    Rig g(c);
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
}

// ===================== 解鎖條件 =====================
[[maybe_unused]] static void test_unlock_sequence_frames() {
    Rig g;
    g.bootOnly();
    const size_t mark = g.t.writes.size();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    expectPrefix(g, mark, {"R20A5x2", "R20A2x1", "W200D=0003", "S2088=0,0", "W200E=0008", "R20A2x1", "R20A5x2"});
    TEST_ASSERT_TRUE(g.log.has(",ARMING"));
    TEST_ASSERT_TRUE(g.log.has(",ARMED"));
}
static void test_swa_already_on_at_boot_does_not_unlock() {
    Rig g;
    g.r.ch[kArm] = 2000;
    g.bootOnly();
    g.run(2000);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: SWA already on"));
    g.r.ch[kArm] = 1000;  // 看過關閉之後才能解鎖
    g.run(100);
    g.r.ch[kArm] = 2000;
    g.run(700);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
}
static void test_throttle_must_be_centered_for_half_a_second() {
    Rig g;
    g.bootOnly();
    g.r.ch[kArm] = 1000;
    g.r.ch[kThrottle] = 1700;  // 不在中位
    g.run(1000);
    g.r.ch[kArm] = 2000;
    g.run(300);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    g.r.ch[kThrottle] = 1500 + kDeadband;  // 死區邊界算中位
    g.run(300);                            // 才 300 ms
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    g.run(400);                            // 累計 ≥ 500 ms
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
}
static void test_throttle_leaving_center_restarts_the_timer() {
    Rig g;
    g.bootOnly();
    g.r.ch[kArm] = 1000;
    g.run(100);
    g.r.ch[kThrottle] = 1700;
    g.run(100);
    g.r.ch[kThrottle] = 1500;
    g.r.ch[kArm] = 2000;
    g.run(300);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    g.run(400);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
}
static void test_no_unlock_unless_receiving() {
    for (RemoteStatus st : {RemoteStatus::WAITING, RemoteStatus::STALE}) {
        Rig g;
        g.bootOnly();
        g.r.st = RemoteStatus::RECEIVING;
        g.r.ch[kArm] = 1000;
        g.run(100);
        g.r.st = st;
        g.r.ch[kArm] = 2000;
        g.run(1500);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    }
}
static void test_no_unlock_when_driver_enabled_already() {
    Rig g;
    g.d.statusWord = 0x4040;
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: 20A2h=4040 (locked)"));
    TEST_ASSERT_FALSE(g.log.has("already enabled"));
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
}
// ===================== 20A2h 狀態字（V4 RS485 §六：00 解軸、40 鎖軸、80 急停、C0 報警）=====================
// 兩軸皆報警（C0C0）：dryrun 只顯示並放行（未接馬達的 Hall 故障會讓驅動器報警）；live 擋住。
static void test_status_alarm_passes_in_dryrun_and_blocks_in_live() {
    Rig g;
    g.d.statusWord = 0xC0C0;
    g.bootOnly();
    g.unlockViaSwitch();
#ifdef DRIVE_DRYRUN
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# would-block: 20A2h=C0C0 (alarm)"));
    TEST_ASSERT_FALSE(g.log.has("# ARM blocked"));
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 0D 00 03 53 C8"));
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 0E 00 08 E2 0F"));
#else
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: 20A2h=C0C0 (alarm)"));
    TEST_ASSERT_FALSE(g.log.has("would-block: 20A2h"));
#endif
    TEST_ASSERT_FALSE(g.log.has("already enabled"));
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
}
// 鎖軸（40）、急停（80）與混合狀態：dryrun、live 都擋，訊息用真實狀態名稱。
static void test_status_locked_estop_and_mixed_block_in_both_configs() {
    struct Case { uint16_t word; const char* text; };
    const Case cases[] = {
        {0x4040, "# ARM blocked: 20A2h=4040 (locked)"},
        {0x8080, "# ARM blocked: 20A2h=8080 (estop)"},
        {0xC000, "# ARM blocked: 20A2h=C000 (L alarm, R released)"},
        {0xC040, "# ARM blocked: 20A2h=C040 (L alarm, R locked)"},
    };
    for (const Case& c : cases) {
        Rig g;
        g.d.statusWord = c.word;
        g.bootOnly();
        g.unlockViaSwitch();
        TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(DriveState::DISARMED), static_cast<int>(g.fsm.state()), c.text);
        TEST_ASSERT_TRUE_MESSAGE(g.log.has(c.text), c.text);
        TEST_ASSERT_FALSE_MESSAGE(g.log.has("would-block: 20A2h"), c.text);
        TEST_ASSERT_FALSE_MESSAGE(g.log.has("already enabled"), c.text);
        TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    }
}
// 擋住時約每秒才重讀一次、同一狀態只印一次、狀態改變才再印；原因消失後 ≥1 s 內可解鎖。
static void test_blocked_status_retries_once_per_second_and_prints_once() {
    Rig g;
    g.d.statusWord = 0x4040;
    g.bootOnly();
    const size_t mark = g.t.writes.size();
    g.unlockViaSwitch();  // 約 700 ms
    g.run(2000);          // 共約 2.7 s：重試應在約 0.05、1.05、2.05 s
    size_t reads = 0;
    for (const std::string& s : describeAll(g.t.writes, mark)) if (s == "R20A2x1") ++reads;
    TEST_ASSERT_TRUE_MESSAGE(reads >= 2 && reads <= 3, "擋住時每秒最多重讀一次");
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# ARM blocked: 20A2h=4040 (locked)"));
    g.d.statusWord = 0x8080;
    g.run(1100);
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# ARM blocked: 20A2h=8080 (estop)"));  // 狀態改變才再印
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# ARM blocked: 20A2h=4040 (locked)")); // 沒有重複
    g.d.statusWord = 0x0000;
    g.run(1100);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
}
// SWA 撥關再開：被擋住的原因重新顯示並立即重試。
static void test_switch_cycle_shows_the_blocked_reason_again() {
    Rig g;
    g.d.statusWord = 0x4040;
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# ARM blocked: 20A2h=4040 (locked)"));
    g.r.ch[kArm] = 1000;
    g.run(100);
    g.r.ch[kArm] = 2000;
    g.run(700);
    TEST_ASSERT_EQUAL_INT(2, g.log.count("# ARM blocked: 20A2h=4040 (locked)"));
}
static void test_no_unlock_without_failsafe_verification() {
    FsmConfig c = Rig::defaultConfig();
    c.failsafeVerified = false;
    Rig g(c);
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: T2 failsafe not verified"));
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
}
static void test_comm_error_while_checking_unlock_latches() {
    Rig g;
    g.bootOnly();
    g.r.ch[kArm] = 1000;
    g.run(100);
    g.d.dropAll = true;
    g.r.ch[kArm] = 2000;
    g.run(700);
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::COMM_ERROR, g.fsm.faultReason());
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());  // 沒使能過，不送停止指令
}

#ifndef DRIVE_DRYRUN
static void test_live_driver_fault_blocks_unlock() {
    Rig g;
    g.d.faultL = 0x0200;  // Hall 錯誤
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: fault 0x0200"));
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    g.d.faultL = 0;
    g.d.faultR = 0x0001;
    g.r.ch[kArm] = 1000; g.run(100); g.r.ch[kArm] = 2000; g.run(700);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# ARM blocked: fault 0x0001"));
    g.d.faultR = 0;
    g.run(1100);  // 被擋住後至少等 1 s 才再讀驅動器（kBlockRetryMs）
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());  // 故障消失後可解鎖
}
static void test_arming_fails_if_enable_did_not_take_effect() {
    Rig g;
    g.bootOnly();
    g.d.dropWrites = true;  // 寫入沒有回應
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::COMM_ERROR, g.fsm.faultReason());
    TEST_ASSERT_TRUE(g.sawFrame("W200E=0005"));  // 已進入 ARMING，所以送緊急停止
}
static void test_arming_fails_when_status_not_enabled_afterwards() {
    Rig g;
    g.bootOnly();
    g.t.responder = [&g](const std::vector<uint8_t>& q) {
        FakeDriver& d = g.d;
        if (q.size() >= 6 && q[1] == 0x06 && q[2] == 0x20 && q[3] == 0x0E && q[5] == 0x08) {
            return ScriptedReply{std::vector<uint8_t>(q.begin(), q.end()), 2};  // 回應 OK，但驅動器沒有真的使能
        }
        return d.handle(q);
    };
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::DRIVER_FAULT, g.fsm.faultReason());
}
#endif

// ===================== ARMED =====================
[[maybe_unused]] static void test_armed_cycle_frames() {
    auto g = armedRig();
    g->r.ch[kThrottle] = 1500;
    const size_t mark = g->t.writes.size();
    g->run(100);
    Frames got = describeAll(g->t.writes, mark);
    TEST_ASSERT_TRUE(got.size() >= 3);
    TEST_ASSERT_EQUAL_STRING("S2088=0,0", got[0].c_str());   // 保活寫入
    TEST_ASSERT_EQUAL_STRING("R20A5x2", got[1].c_str());     // 故障碼
    TEST_ASSERT_EQUAL_STRING("R20ABx4", got[2].c_str());     // 速度與轉矩
}
[[maybe_unused]] static void test_slew_to_limit_at_3_rpm_per_50ms_and_keepalive() {
    auto g = armedRig();
    g->r.ch[kThrottle] = 2000;
    const size_t mark = g->t.driveWrites.size();
    g->run(2500);
    int prev = 0, firstNonZero = -1, firstFull = -1;
    uint32_t prevTime = 0;
    for (size_t i = mark; i < g->t.driveWrites.size(); ++i) {
        const auto& f = g->t.driveWrites[i];
        if (f[1] != 0x10) continue;
        const int l = static_cast<int16_t>((f[7] << 8) | f[8]);
        const int r = static_cast<int16_t>((f[9] << 8) | f[10]);
        TEST_ASSERT_EQUAL_INT(l, r);                         // 轉向混控關閉：左右同值
        TEST_ASSERT_TRUE(l >= prev);                         // 單調上升
        // 斜坡是「速率」：相鄰兩次寫入的增量 ≤ 速率 × 實際間隔（再容許 1 個 raw 單位的取整）。名目間隔 50 ms ＝ 3.0 r/min。
        if (prevTime > 0) {
            const float allowed = kSlewRpmPerSec * static_cast<float>(g->t.driveWriteTimes[i] - prevTime) / 1000.0f + 1.0f;
            char why[96];
            std::snprintf(why, sizeof why, "增量超過 60 r/min/s × 間隔：prev=%d l=%d t=%u", prev, l, static_cast<unsigned>(g->t.driveWriteTimes[i]));
            TEST_ASSERT_TRUE_MESSAGE(static_cast<float>(l - prev) <= allowed, why);
        }
        prevTime = g->t.driveWriteTimes[i];
        TEST_ASSERT_TRUE(l <= 60);                           // 不超過上限
        if (l > 0 && firstNonZero < 0) firstNonZero = static_cast<int>(g->t.driveWriteTimes[i]);
        if (l == 60 && firstFull < 0) firstFull = static_cast<int>(g->t.driveWriteTimes[i]);
        prev = l;
    }
    TEST_ASSERT_EQUAL_INT(60, prev);
    TEST_ASSERT_TRUE(firstNonZero > 0 && firstFull > 0);
    TEST_ASSERT_TRUE_MESSAGE(firstFull - firstNonZero >= 850 && firstFull - firstNonZero <= 1050, "0 → 上限約 1 s（每 50 ms 3.0 r/min）");
    uint32_t last = 0;  // 保活：ARMED 期間每個 FC 0x10 寫入的間隔 ≤ 100 ms
    for (size_t i = mark; i < g->t.driveWrites.size(); ++i) {
        if (g->t.driveWrites[i][1] != 0x10) continue;
        if (last != 0) TEST_ASSERT_TRUE_MESSAGE(g->t.driveWriteTimes[i] - last <= kKeepaliveMaxMs, "保活間隔超過 100 ms");
        last = g->t.driveWriteTimes[i];
    }
}
[[maybe_unused]] static void test_reverse_and_resolution_A() {
    Rig g;
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kThrottle] = 1000;
    g.run(2500);  // 0 → -60 r/min 約 1 s
    const auto& f = g.t.driveWrites.back();
    TEST_ASSERT_EQUAL_HEX8(0x10, f[1]);
    TEST_ASSERT_EQUAL_INT16(-600, static_cast<int16_t>((f[7] << 8) | f[8]));    // -60 r/min × 10（2022h＝A）
    TEST_ASSERT_EQUAL_INT16(-600, static_cast<int16_t>((f[9] << 8) | f[10]));
}
[[maybe_unused]] static void test_swa_off_disarms_in_documented_order() {
    auto g = armedRig();
    g->r.ch[kThrottle] = 2000;
    g->run(300);
    const size_t mark = g->t.writes.size();
    g->r.ch[kArm] = 1000;
    g->run(100);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());
    expectPrefix(*g, mark, {"S2088=0,0", "W200E=0007"});   // 先速度 0，再停機
    TEST_ASSERT_TRUE(g->log.has(",DISARMING"));
    // 重新解鎖：SWA 關閉過了，但油門要先回中位 ≥ 0.5 s
    g->r.ch[kArm] = 2000;
    g->run(3100);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());   // 油門還在 2000
    g->r.ch[kThrottle] = 1500;
    g->run(300);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());
    g->run(400);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g->fsm.state());
}
[[maybe_unused]] static void test_stale_disarms_and_requires_swa_to_be_seen_off() {
    auto g = armedRig();
    g->r.ch[kThrottle] = 2000;
    g->run(200);
    const size_t mark = g->t.writes.size();
    g->r.st = RemoteStatus::STALE;
    g->run(100);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());
    expectPrefix(*g, mark, {"S2088=0,0", "W200E=0007"});
    g->r.st = RemoteStatus::RECEIVING;   // 訊號回來，SWA 仍然打開
    g->r.ch[kThrottle] = 1500;
    g->run(3200);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());   // 沒看過 SWA 關閉，不得重新解鎖
    g->r.ch[kArm] = 1000;
    g->run(100);
    g->r.ch[kArm] = 2000;
    g->run(700);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g->fsm.state());
}
static void test_waiting_status_also_disarms() {
    auto g = armedRig();
    g->r.st = RemoteStatus::WAITING;
    g->run(100);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());
}

static void test_arming_and_both_disarm_paths_always_log_write_t_lines() {
    for (bool stale : {false, true}) {
        Rig g;
        g.bootOnly();
        g.link.setLogAll(false);  // 模擬先前為非取樣週期
        g.unlockViaSwitch();
        TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
        const int arming = g.log.indexOf(",ARMING");
        TEST_ASSERT_TRUE(arming >= 0);
        const size_t start = static_cast<size_t>(arming);
        const int mode = g.log.indexOf(",01,06,200D,1,OK,", start);
        const int zero = g.log.indexOf(",01,10,2088,2,OK,", start);
        const int enable = g.log.indexOf(",01,06,200E,1,OK,", start);
        TEST_ASSERT_TRUE(arming < mode && mode < zero && zero < enable && enable < g.log.indexOf(",ARMED", start));
        TEST_ASSERT_TRUE(g.log.lines[static_cast<size_t>(enable)].find("200E=0008") != std::string::npos);

        g.link.setLogAll(false);
        if (stale) g.r.st = RemoteStatus::STALE;
        else g.r.ch[kArm] = 1000;
        g.run(100);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        const int disarming = g.log.indexOf(",DISARMING");
        TEST_ASSERT_TRUE(disarming >= 0);
        const size_t stopStart = static_cast<size_t>(disarming);
        const int stopZero = g.log.indexOf(",01,10,2088,2,OK,", stopStart);
        const int stop = g.log.indexOf(",01,06,200E,1,OK,", stopStart);
        TEST_ASSERT_TRUE(disarming < stopZero && stopZero < stop && stop < g.log.indexOf(",DISARMED", stopStart));
        for (int index : {zero, stopZero}) {
            TEST_ASSERT_TRUE(g.log.lines[static_cast<size_t>(index)].find("2088=0000;2089=0000") != std::string::npos);
        }
        TEST_ASSERT_TRUE(g.log.lines[static_cast<size_t>(stop)].find("200E=0007") != std::string::npos);
#ifdef DRIVE_DRYRUN
        for (int index : {mode, zero, enable, stopZero, stop}) {
            TEST_ASSERT_TRUE(g.log.lines[static_cast<size_t>(index)].find(",OK,0,-,") != std::string::npos);
        }
        TEST_ASSERT_TRUE(g.t.driveWrites.empty());
#endif
    }
}

static void test_stop_feedback_reads_60_blocks_and_reports_each_not_reached_once() {
    auto g = armedRig();
    g->d.actualVelL = 10;
    g->d.actualVelR = -10;  // ±1.0 r/min 都尚未達嚴格門檻
    g->r.ch[kArm] = 1000;
    g->run(100);
    const int disarming = g->log.indexOf(",DISARMING");
    TEST_ASSERT_TRUE(disarming >= 0);
    const int disarmed = g->log.indexOf(",DISARMED", static_cast<size_t>(disarming));
    TEST_ASSERT_TRUE(disarmed > disarming);
    const auto disarmedMs = std::stoul(g->log.lines[static_cast<size_t>(disarmed)].substr(2));
    g->run(static_cast<uint32_t>(disarmedMs + 2900 - g->t.now));
    TEST_ASSERT_FALSE(g->log.has("# STOP"));
    g->run(300);

    size_t count = 0;
    for (size_t i = static_cast<size_t>(disarmed) + 1; i < g->log.lines.size(); ++i) {
        const auto& line = g->log.lines[i];
        if (line.find(",01,03,20AB,4,OK,") == std::string::npos) continue;
        const auto elapsed = std::stoul(line.substr(2)) - disarmedMs;
        TEST_ASSERT_EQUAL_UINT(count, elapsed / 50);
        ++count;
    }
    TEST_ASSERT_EQUAL_UINT(60, count);
    for (const char* decoded : {",actual_velocity_L,", ",actual_velocity_R,", ",actual_torque_L,", ",actual_torque_R,"}) {
        unsigned samples = 0;
        for (size_t i = static_cast<size_t>(disarmed) + 1; i < g->log.lines.size(); ++i) {
            if (g->log.lines[i].find(decoded) != std::string::npos) ++samples;
        }
        TEST_ASSERT_EQUAL_UINT_MESSAGE(60, samples, decoded);
    }
    TEST_ASSERT_EQUAL_INT(1, g->log.count("# STOP L not_reached"));
    TEST_ASSERT_EQUAL_INT(1, g->log.count("# STOP R not_reached"));
}

static void test_stop_feedback_records_first_threshold_crossing_and_blocks_rearming() {
    auto g = armedRig();
    g->d.actualVelL = 25;
    g->d.actualVelR = -10;
    g->r.ch[kArm] = 1000;
    g->run(100);
    const int disarming = g->log.indexOf(",DISARMING");
    TEST_ASSERT_TRUE(disarming >= 0);
    const int disarmed = g->log.indexOf(",DISARMED", static_cast<size_t>(disarming));
    TEST_ASSERT_TRUE(disarmed > disarming);
    const size_t start = static_cast<size_t>(disarmed);
    const auto disarmingMs = std::stoul(g->log.lines[static_cast<size_t>(disarming)].substr(2));
    const auto disarmedMs = std::stoul(g->log.lines[start].substr(2));
    const size_t framesBeforeRearm = g->t.driveWrites.size();
    g->r.ch[kArm] = 2000;
    g->d.actualVelL = -9;
    g->run(200);
    TEST_ASSERT_TRUE(g->log.has("# STOP L ms="));
    TEST_ASSERT_FALSE(g->log.has("# STOP R"));
    g->d.actualVelR = 9;
    g->run(200);
    const char* const feedback[] = {",actual_velocity_L,-0.9,", ",actual_velocity_R,0.9,"};
    for (int wheel = 0; wheel < 2; ++wheel) {
        const int sample = g->log.indexOf(feedback[wheel], start);
        TEST_ASSERT_TRUE(sample >= 0);
        const auto sampleMs = std::stoul(g->log.lines[static_cast<size_t>(sample)].substr(2));
        const std::string stop = std::string("# STOP ") + (wheel == 0 ? 'L' : 'R') + " ms=" +
                                 std::to_string(sampleMs - disarmingMs);
        TEST_ASSERT_TRUE(g->log.has(stop.c_str()));
    }
    g->run(static_cast<uint32_t>(disarmedMs + 2900 - g->t.now));
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g->fsm.state());
    TEST_ASSERT_EQUAL_UINT(framesBeforeRearm, g->t.driveWrites.size());
    TEST_ASSERT_EQUAL_INT(-1, g->log.indexOf(",ARMING", start));
    g->run(180);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g->fsm.state());
    TEST_ASSERT_EQUAL_INT(1, g->log.count("# STOP L"));
    TEST_ASSERT_EQUAL_INT(1, g->log.count("# STOP R"));
}

static void test_stop_feedback_read_error_latches_with_no_further_requests() {
    auto g = armedRig();
    g->r.ch[kArm] = 1000;
    g->run(100);
    const auto mark = g->t.writes.size();
    const auto driveMark = g->t.driveWrites.size();
    g->d.dropReadAddrs = {0x20AB};
    g->run(200);
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g->fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::COMM_ERROR, g->fsm.faultReason());
    TEST_ASSERT_EQUAL_UINT(mark + 1, g->t.writes.size());
    TEST_ASSERT_EQUAL_STRING("R20ABx4", describe(g->t.writes.back()).c_str());
    TEST_ASSERT_EQUAL_UINT(driveMark, g->t.driveWrites.size());
    g->d.dropReadAddrs.clear();
    g->r.ch[kArm] = 2000;
    g->run(4000);
    TEST_ASSERT_EQUAL_UINT(mark + 1, g->t.writes.size());
    TEST_ASSERT_FALSE(g->log.has("not_reached"));
}

#ifndef DRIVE_DRYRUN
static void expectLatchedAfterEmergency(Rig& g, size_t mark, FaultReason why) {
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(why, g.fsm.faultReason());
    Frames got = describeAll(g.t.writes, mark);
    // 故障路徑：先 200Eh＝0x05，再 2088h＝0,0，且之後不再送出任何請求
    int e = -1;
    for (size_t i = 0; i < got.size(); ++i) if (got[i] == "W200E=0005") { e = static_cast<int>(i); break; }
    TEST_ASSERT_TRUE_MESSAGE(e >= 0, "沒有送出急停");
    TEST_ASSERT_TRUE_MESSAGE(static_cast<size_t>(e) + 1 < got.size(), "急停之後沒有再送 2088h＝0,0");
    TEST_ASSERT_EQUAL_STRING("S2088=0,0", got[static_cast<size_t>(e) + 1].c_str());
    TEST_ASSERT_EQUAL_UINT32(static_cast<size_t>(e) + 2, got.size());
    const size_t total = g.t.writes.size();
    g.run(1500);
    TEST_ASSERT_EQUAL_UINT32(total, g.t.writes.size());
    TEST_ASSERT_TRUE(g.log.has("S,"));
    TEST_ASSERT_TRUE(g.log.has(",FAULT_STOP"));
    TEST_ASSERT_TRUE(g.log.has(",LATCHED"));
    TEST_ASSERT_TRUE(g.log.has("# LATCHED reason="));
}
static void test_driver_fault_left_or_right_stops() {
    for (int side = 0; side < 2; ++side) {
        auto g = armedRig();
        g->r.ch[kThrottle] = 2000;
        g->run(200);
        const size_t mark = g->t.writes.size();
        (side == 0 ? g->d.faultL : g->d.faultR) = 0x0004;
        g->run(100);
        expectLatchedAfterEmergency(*g, mark, FaultReason::DRIVER_FAULT);
        TEST_ASSERT_EQUAL_UINT32(0x0004, g->fsm.faultDetail());
        TEST_ASSERT_TRUE(g->log.has("# LATCHED reason=DRIVER_FAULT detail=0x4"));
    }
}
static void test_comm_timeout_stops() {
    auto g = armedRig();
    g->run(200);
    const size_t mark = g->t.writes.size();
    g->d.dropAll = true;
    g->run(100);
    expectLatchedAfterEmergency(*g, mark, FaultReason::COMM_ERROR);
    TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(Status::TIMEOUT), g->fsm.faultDetail());
}
static void test_exception_reply_stops() {
    auto g = armedRig();
    g->run(200);
    const size_t mark = g->t.writes.size();
    g->d.exceptionOnWrite = true;
    g->run(100);
    // 例外回應也視為通訊錯誤；緊急停止的回應同樣是例外，但不影響序列
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g->fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::COMM_ERROR, g->fsm.faultReason());
    TEST_ASSERT_TRUE(g->sawFrame("W200E=0005"));
    (void)mark;
}
static void test_write_mismatch_stops() {
    auto g = armedRig();
    g->run(200);
    const size_t mark = g->t.writes.size();
    g->d.corruptMultiReply = true;
    g->run(100);
    expectLatchedAfterEmergency(*g, mark, FaultReason::WRITE_MISMATCH);
}
// CH3 預設 1500，L=60，最大外輪指令 90，超速門檻 108.0 r/min。
static void test_overspeed_over_limit_factor_stops_and_boundary_does_not() {
    {
        auto g = armedRig();
        g->d.actualVelL = 1080;
        g->d.actualVelR = -1080;
        g->run(300);
        TEST_ASSERT_EQUAL(DriveState::ARMED, g->fsm.state());
    }
    for (int side = 0; side < 2; ++side) {
        auto g = armedRig();
        g->run(100);
        const size_t mark = g->t.writes.size();
        (side == 0 ? g->d.actualVelL : g->d.actualVelR) = side == 0 ? 1081 : -1081;
        g->run(100);
        expectLatchedAfterEmergency(*g, mark, FaultReason::OVERSPEED);
        TEST_ASSERT_EQUAL_UINT32(1081, g->fsm.faultDetail());
    }
}
static void test_rejected_request_stops_and_emergency_still_goes_out() {
    auto g = armedRig();
    g->r.ch[kThrottle] = 2000;
    g->run(100);
    const size_t mark = g->t.writes.size();
    g->link.setLimitRaw(5);  // 模擬程式錯誤：要送出的速度超過寫入 guard 的上限
    g->run(600);
    expectLatchedAfterEmergency(*g, mark, FaultReason::REJECTED);
    TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(Status::REJECTED_VALUE), g->fsm.faultDetail());
}
static void test_tx_fail_stops() {
    auto g = armedRig();
    g->run(100);
    const size_t drv = g->t.driveWrites.size();
    g->t.refuse = true;
    g->run(100);
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g->fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::TX_FAIL, g->fsm.faultReason());
    TEST_ASSERT_EQUAL_UINT32(drv, g->t.driveWrites.size());  // 拒絕寫入：一個位元組都沒送
}
static void test_driver_fault_while_disarmed_is_ignored_until_unlock_attempt() {
    Rig g;
    g.bootOnly();
    g.d.faultL = 0x0200;
    g.run(2000);  // 沒有解鎖企圖，不讀故障碼，也不送任何東西
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
}
static void test_motion_stops_when_comm_dies_even_if_emergency_fails() {
    auto g = armedRig();
    g->r.ch[kThrottle] = 2000;
    g->run(300);
    g->d.dropAll = true;
    g->run(100);
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g->fsm.state());
    // 通訊壞掉時緊急停止也送不到：驅動器靠 2000h 掉線保護停機（這裡只驗證我們有送、且不再繼續送）
    TEST_ASSERT_TRUE(g->sawFrame("W200E=0005"));
}
#endif

// ===================== 全域性質 =====================
static void test_no_frame_outside_the_whitelist_and_never_0x06_clear() {
    auto g = armedRig();
    WriteGuard guard;
    guard.setLimitRaw(60);
    g->r.ch[kThrottle] = 2000;
    g->run(500);
    g->r.ch[kThrottle] = 1000;
    g->run(1000);
    g->r.ch[kArm] = 1000;
    g->run(200);
    g->r.ch[kArm] = 2000;
    g->r.ch[kThrottle] = 1500;
    g->run(800);
    g->d.faultL = 0x0200;
#ifndef DRIVE_DRYRUN
    g->run(300);
#endif
    TEST_ASSERT_TRUE(g->t.writes.size() > 20);
    for (const auto& f : g->t.writes) {
        TEST_ASSERT_EQUAL_MESSAGE(Status::OK, guard.check(f.data(), f.size()), describe(f).c_str());
        TEST_ASSERT_EQUAL_UINT8(1, f[0]);
        if (f[1] == 0x06) {
            const unsigned val = (f[4] << 8) | f[5];
            TEST_ASSERT_TRUE_MESSAGE(!(f[2] == 0x20 && f[3] == 0x0E && val == 0x06), "狀態機不得自動清故障（0x06）");
            const unsigned addr = (f[2] << 8) | f[3];
            TEST_ASSERT_TRUE(addr == 0x200D || addr == 0x200E || addr == 0x2000);
        }
        if (f[1] == 0x10) TEST_ASSERT_EQUAL_HEX8(0x20, f[2]);
    }
}
static void test_state_names() {
    TEST_ASSERT_EQUAL_STRING("BOOT", driveStateName(DriveState::BOOT));
    TEST_ASSERT_EQUAL_STRING("DISARMED", driveStateName(DriveState::DISARMED));
    TEST_ASSERT_EQUAL_STRING("ARMING", driveStateName(DriveState::ARMING));
    TEST_ASSERT_EQUAL_STRING("ARMED", driveStateName(DriveState::ARMED));
    TEST_ASSERT_EQUAL_STRING("DISARMING", driveStateName(DriveState::DISARMING));
    TEST_ASSERT_EQUAL_STRING("FAULT_STOP", driveStateName(DriveState::FAULT_STOP));
    TEST_ASSERT_EQUAL_STRING("LATCHED", driveStateName(DriveState::LATCHED));
    TEST_ASSERT_EQUAL_STRING("OVERSPEED", faultReasonName(FaultReason::OVERSPEED));
    TEST_ASSERT_EQUAL_STRING("TX_FAIL", faultReasonName(FaultReason::TX_FAIL));
    TEST_ASSERT_EQUAL(FaultReason::REJECTED, faultReasonFor(Status::REJECTED_REG));
    TEST_ASSERT_EQUAL(FaultReason::COMM_ERROR, faultReasonFor(Status::CRC_ERR));
    TEST_ASSERT_EQUAL(FaultReason::NONE, faultReasonFor(Status::OK));
}

// ===================== 左右方向正負號（T3/T4 實測 2026-11-23：左輪正確、右輪相反 → kRightSign＝-1）=====================
static void test_real_signs_are_left_plus_and_right_minus() {
    static_assert(kLeftSign == 1 && kRightSign == -1, "T3/T4 實測：左輪不變、右輪取反");
    const FsmConfig c = Rig::realConfig();
    TEST_ASSERT_EQUAL_INT(1, c.leftSign);
    TEST_ASSERT_EQUAL_INT(-1, c.rightSign);
}
// 寫入端：右輪寫入取反。每一個 C 行都是 right＝-left，前進（+60,-60）與後退（-60,+60）都檢查。
static void test_real_signs_write_right_wheel_reversed() {
    Rig g(Rig::realConfig());
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    g.r.ch[kThrottle] = 2000;
    g.run(2500);                // 0 → +60 約 1 s
    g.r.ch[kThrottle] = 1000;
    g.run(4000);                // +60 → -60 約 2 s
    int checked = 0;
    bool sawForward = false, sawReverse = false;
    for (const std::string& l : g.log.lines) {
        unsigned ms = 0, thr = 0;
        float cmd = 0;
        int left = 0, right = 0;
        if (std::sscanf(l.c_str(), "C,%u,%u,%f,%d,%d", &ms, &thr, &cmd, &left, &right) != 5) continue;
        TEST_ASSERT_EQUAL_INT_MESSAGE(left, -right, l.c_str());
        sawForward = sawForward || (left == 60 && right == -60);
        sawReverse = sawReverse || (left == -60 && right == 60);
        ++checked;
    }
    TEST_ASSERT_TRUE(checked > 20);
    TEST_ASSERT_TRUE_MESSAGE(sawForward, "沒有看到前進的 +60,-60");
    TEST_ASSERT_TRUE_MESSAGE(sawReverse, "沒有看到後退的 -60,+60");
#ifdef DRIVE_DRYRUN
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 10 20 88 00 02 04 00 3C FF C4"));
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 10 20 88 00 02 04 FF C4 00 3C"));
#else
    TEST_ASSERT_TRUE(g.sawFrame("S2088=60,-60"));
    TEST_ASSERT_TRUE(g.sawFrame("S2088=-60,60"));
#endif
}
// 讀回端：D 行的 actual_velocity 用同一組正負號，油門往上時兩輪都是正值。
static void test_real_signs_normalize_feedback_in_d_lines() {
    Rig g(Rig::realConfig());
    g.d.actualVelL = 600;   // 驅動器的原始回授：左輪寫 +60 → +60.0；右輪寫 -60 → -60.0
    g.d.actualVelR = -600;
    g.bootOnly();
    g.unlockViaSwitch();
    g.run(600);             // ARMED 的 D 行每 10 個週期（500 ms）才完整記錄一次
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has(",actual_velocity_L,60.0,r/min"));
    TEST_ASSERT_TRUE(g.log.has(",actual_velocity_R,60.0,r/min"));
    TEST_ASSERT_FALSE(g.log.has(",actual_velocity_R,-60.0,r/min"));
    // 對照：左右同號的設定下，右輪原始值原樣顯示
    Rig h;
    h.d.actualVelR = -600;
    h.bootOnly();
    h.unlockViaSwitch();
    h.run(600);
    TEST_ASSERT_TRUE(h.log.has(",actual_velocity_R,-60.0,r/min"));
}

// 兩個 native 環境都用假遙控器測混控；既有 Rig 預設仍走直行路徑。
constexpr int kSteer = 3;
static FsmConfig steeringConfig() {
    FsmConfig c = Rig::realConfig();
    c.steerCh = kSteer;
    return c;
}

struct SteeringCommand {
    unsigned ms = 0, throttle = 0;
    float chassisRpm = 0, steerRpm = 0, leftTarget = 0, rightTarget = 0;
    int leftRaw = 0, rightRaw = 0;
};

static int parseSteeringCommand(const std::string& line, SteeringCommand& c) {
    return std::sscanf(line.c_str(), "C,%u,%u,%f,%d,%d,%f,%f,%f", &c.ms, &c.throttle, &c.chassisRpm,
                       &c.leftRaw, &c.rightRaw, &c.steerRpm, &c.leftTarget, &c.rightTarget);
}

static void expectSteeringTarget(const Rig& g, float steer, float left, float right, int leftRaw, int rightRaw) {
    for (auto it = g.log.lines.rbegin(); it != g.log.lines.rend(); ++it) {
        if (it->compare(0, 2, "C,") != 0) continue;
        SteeringCommand c;
        TEST_ASSERT_EQUAL_INT(8, parseSteeringCommand(*it, c));
        TEST_ASSERT_EQUAL_UINT(g.r.ch[kThrottle], c.throttle);
        // C 行的三個目標欄位都只印到小數一位。
        TEST_ASSERT_FLOAT_WITHIN(0.051f, steer, c.steerRpm);
        TEST_ASSERT_FLOAT_WITHIN(0.051f, left, c.leftTarget);
        TEST_ASSERT_FLOAT_WITHIN(0.051f, right, c.rightTarget);
        TEST_ASSERT_EQUAL_INT(leftRaw, c.leftRaw);
        TEST_ASSERT_EQUAL_INT(rightRaw, c.rightRaw);
        return;
    }
    TEST_FAIL_MESSAGE("找不到指令 C 行");
}

static void test_steering_maps_deadband_and_turns_both_ways_in_forward_and_reverse() {
    Rig g(steeringConfig());
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    g.unlockViaSwitch();
    struct Case { unsigned throttle, steer; float diff, left, right; int rawL, rawR; };
    const Case cases[] = {
        {1770, 1500, 0, 30, 30, 300, -300},
        {1770, 1460, 0, 30, 30, 300, -300},
        {1770, 1540, 0, 30, 30, 300, -300},
        {1770, 1546, 0.25f, 30, 29.5f, 300, -295},
        {1770, 1454, -0.25f, 29.5f, 30, 295, -300},
        {1770, 1720, 7.5f, 30, 15, 300, -150},
        {1770, 1810, 11.25f, 30, 7.5f, 300, -75},
        {1770, 1900, 15, 30, 0, 300, 0},
        {2000, 1100, -30, 0, 60, 0, -600},
        {1230, 1280, 7.5f, -15, -30, -150, 300},
        {1230, 1720, -7.5f, -30, -15, -300, 150},
        {1230, 2000, -15, -30, 0, -300, 0},
        {1500, 1540, 0, 0, 0, 0, 0},
    };
    for (const auto& c : cases) {
        g.r.ch[kThrottle] = c.throttle;
        g.r.ch[kSteer] = c.steer;
        g.run(2500);
        TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
        expectSteeringTarget(g, c.diff, c.left, c.right, c.rawL, c.rawR);
    }
    // 確認混控經過現有 2088h／2089h 路徑，右輪符號只在送出前套用。
#ifdef DRIVE_DRYRUN
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 10 20 88 00 02 04 FE D4 00 00"));
    TEST_ASSERT_TRUE(g.t.driveWrites.empty());
#else
    TEST_ASSERT_TRUE(g.sawFrame("S2088=-300,0"));
#endif
}

static void test_arc_turns_mirror_at_full_and_half_throw_and_cap_each_wheel() {
    Rig g(steeringConfig());
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    g.unlockViaSwitch();
    struct Case { uint16_t throttle, steer, knob; float left, right; };
    const Case cases[] = {
        {1500, 1100, 1000, 30, 45}, {1500, 1900, 1000, 45, 30},
        {1500, 1100, 1500, 60, 90}, {1500, 1900, 1500, 90, 60},
        {1500, 1100, 2000, 90, 100}, {1500, 1900, 2000, 100, 90},
        {1460, 1280, 1000, 15, 22.5f}, {1540, 1720, 1000, 22.5f, 15},
        {1460, 1280, 2000, 45, 67.5f}, {1540, 1720, 2000, 67.5f, 45},
        {1500, 1460, 2000, 0, 0}, {1500, 1540, 2000, 0, 0},
    };
    for (const auto& c : cases) {
        g.r.ch[kThrottle] = c.throttle;
        g.r.ch[kSteer] = c.steer;
        g.r.ch[kSpeedKnobChannel] = c.knob;
        g.run(2200);
        TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
        expectSteeringTarget(g, (c.left - c.right) * 0.5f, c.left, c.right, c.left * 10, -c.right * 10);
    }
#ifdef DRIVE_DRYRUN
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 10 20 88 00 02 04 03 E8 FC 7C"));
    TEST_ASSERT_TRUE(g.t.driveWrites.empty());
#else
    TEST_ASSERT_TRUE(g.sawFrame("S2088=1000,-900"));
#endif
}

static void test_invalid_speed_knob_disarms_without_using_a_higher_threshold() {
    for (bool strict : {false, true}) {
        auto cfg = steeringConfig();
        cfg.strictSafety = strict;
        for (uint16_t raw : {0, 999, 2001, 65535}) {
            Rig g(cfg);
            g.bootOnly();
            g.r.ch[kSpeedKnobChannel] = 1000;
            g.unlockViaSwitch();
            g.r.ch[kSteer] = 1900;
            g.d.actualVelL = 540;  // 低檔的回授邊界
            g.run(1200);
            TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());

            const auto logMark = g.log.lines.size();
            const auto frameMark = g.t.writes.size();
            g.r.ch[kSpeedKnobChannel] = raw;
            g.run(kControlPeriodMs);
            TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
            TEST_ASSERT_TRUE(g.log.has("# DISARM reason=CH_OUT_OF_RANGE CH3="));
            TEST_ASSERT_EQUAL_INT(-1, g.log.indexOf("C,", logMark));
#ifdef DRIVE_DRYRUN
            const int zero = g.log.indexOf("# DRY W 01 10 20 88 00 02 04 00 00 00 00", logMark);
            const int stop = g.log.indexOf("# DRY W 01 06 20 0E 00 07", logMark);
            TEST_ASSERT_TRUE(zero >= 0 && zero < stop);
            TEST_ASSERT_TRUE(g.t.driveWrites.empty());
            TEST_ASSERT_TRUE(g.t.writes.size() == frameMark ||
                             describe(g.t.writes[frameMark]) == "R20ABx4");
#else
            expectPrefix(g, frameMark, {"S2088=0,0", "W200E=0007"});
#endif
            g.r.ch[kSpeedKnobChannel] = 1000;
            g.r.ch[kSteer] = 1500;
            g.d.actualVelL = 0;
            g.run(3600);
            TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
            g.unlockViaSwitch();
            TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
        }
    }
}

static void test_invalid_speed_knob_blocks_arming() {
    for (bool strict : {false, true}) {
        auto cfg = steeringConfig();
        cfg.strictSafety = strict;
        Rig g(cfg);
        g.bootOnly();
        g.r.ch[kSpeedKnobChannel] = 2001;
        g.unlockViaSwitch();
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_FALSE(g.log.has(",ARMING"));
        TEST_ASSERT_TRUE(g.log.has("# ARM blocked: CH3=2001 out of range 1000-2000"));
        g.r.ch[kSpeedKnobChannel] = 1500;
        g.run(700);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    }
}

static void test_knob_changes_both_arc_targets_but_preserves_slew_and_cap() {
    Rig g(steeringConfig());
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kSteer] = 1900;
    g.r.ch[kSpeedKnobChannel] = 1000;
    g.run(1200);
    expectSteeringTarget(g, 7.5f, 45, 30, 450, -300);

    for (bool high : {true, false}) {
        const size_t mark = g.log.lines.size();
        g.r.ch[kSpeedKnobChannel] = high ? 2000 : 1000;
        g.run(1300);
        SteeringCommand prev;
        bool sawTransition = false;
        for (size_t i = 0; i < g.log.lines.size(); ++i) {
            SteeringCommand current;
            if (parseSteeringCommand(g.log.lines[i], current) != 8) continue;
            TEST_ASSERT_INT_WITHIN(1000, 0, current.leftRaw);
            TEST_ASSERT_INT_WITHIN(1000, 0, current.rightRaw);
            if (i >= mark) {
                const float maxStep = kSlewRpmPerSec * (current.ms - prev.ms) / 100.0f + 1.0f;
                TEST_ASSERT_FLOAT_WITHIN(maxStep, prev.leftRaw, current.leftRaw);
                TEST_ASSERT_FLOAT_WITHIN(maxStep, prev.rightRaw, current.rightRaw);
                if (!sawTransition) {
                    TEST_ASSERT_TRUE(current.leftRaw > 450 && current.leftRaw < 1000);
                    TEST_ASSERT_TRUE(current.rightRaw < -300 && current.rightRaw > -900);
                }
                sawTransition = true;
            }
            prev = current;
        }
        TEST_ASSERT_TRUE(sawTransition);
        if (high) expectSteeringTarget(g, 5, 100, 90, 1000, -900);
        else expectSteeringTarget(g, 7.5f, 45, 30, 450, -300);
    }
}

static void test_steer_mode_logs_edges_only_while_armed_and_receiving() {
    for (auto lost : {RemoteStatus::WAITING, RemoteStatus::STALE, RemoteStatus::RECEIVING}) {
        Rig g(steeringConfig());
        g.bootOnly();
        g.r.ch[kSteer] = 1900;
        g.run(200);
        TEST_ASSERT_EQUAL_INT(0, g.log.count("# STEER MODE"));
        g.r.ch[kSteer] = 1500;
        g.unlockViaSwitch();
        TEST_ASSERT_EQUAL_INT(0, g.log.count("# STEER MODE"));

        g.r.ch[kSteer] = 1100;
        g.r.ch[kSpeedKnobChannel] = 1001;
        g.run(200);
        TEST_ASSERT_TRUE(g.log.has("# STEER MODE arc ch2=1500 ch4=1100 ch3=1001 L=30.06 ms="));
        g.r.ch[kSpeedKnobChannel] = 2000;
        g.r.ch[kSteer] = 1900;
        g.run(200);
        TEST_ASSERT_EQUAL_INT(1, g.log.count("# STEER MODE"));

        g.r.ch[kThrottle] = 1770;
        g.run(200);
        TEST_ASSERT_TRUE(g.log.has("# STEER MODE single ch2=1770 ch4=1900 ch3=2000 L=90.00 ms="));
        g.r.ch[kSteer] = 1540;
        g.run(200);
        TEST_ASSERT_TRUE(g.log.has("# STEER MODE off ch2=1770 ch4=1540 ch3=2000 L=90.00 ms="));
        g.r.ch[kSteer] = 1900;
        g.run(200);
        TEST_ASSERT_EQUAL_INT(4, g.log.count("# STEER MODE"));

        g.r.st = lost;
        if (lost == RemoteStatus::RECEIVING) g.r.ch[kArm] = 1000;
        g.r.ch[kThrottle] = 1500;
        g.run(200);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_EQUAL_INT(4, g.log.count("# STEER MODE"));
        TEST_ASSERT_EQUAL_INT(0, g.log.count("# TURN BOOST"));
    }
}

static void test_knob_limits_straight_and_single_wheel_throttle() {
    Rig g(steeringConfig());
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kThrottle] = 2000;
    for (int rpm : {30, 60, 90}) {
        g.r.ch[kSpeedKnobChannel] = 1000 + 500 * (rpm / 30 - 1);
        g.r.ch[kSteer] = 1500;
        g.run(1700);
        expectSteeringTarget(g, 0, rpm, rpm, rpm, -rpm);
        g.r.ch[kSteer] = 2400;  // 非 strictSafety 的轉向輸入仍夾在滿偏轉
        g.run(1700);
        expectSteeringTarget(g, rpm * 0.5f, rpm, 0, rpm, 0);
    }
    g.r.ch[kThrottle] = 1000;
    g.run(3300);
    expectSteeringTarget(g, -45, -90, 0, -90, 0);
    g.r.ch[kThrottle] = g.r.ch[kSteer] = 1500;
    g.run(1700);
    expectSteeringTarget(g, 0, 0, 0, 0, 0);
}

static void test_steering_each_wheel_slews_and_holds_its_own_target() {
    Rig g(steeringConfig());
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kThrottle] = 1770;
    g.r.ch[kSteer] = 1720;
    g.run(1400);
    SteeringCommand prev;
    bool havePrev = false;
    bool rightAtTargetFirst = false;
    for (const auto& line : g.log.lines) {
        SteeringCommand c;
        if (parseSteeringCommand(line, c) != 8) continue;
        if (havePrev) {
            const float maxStep = kSlewRpmPerSec * (c.ms - prev.ms) / 100.0f + 1.0f;  // 原始值，含取整誤差
            TEST_ASSERT_FLOAT_WITHIN(maxStep, prev.leftRaw, c.leftRaw);
            TEST_ASSERT_FLOAT_WITHIN(maxStep, prev.rightRaw, c.rightRaw);
            rightAtTargetFirst |= c.rightRaw == -150 && c.leftRaw > prev.leftRaw && c.leftRaw < 300;
        }
        prev = c;
        havePrev = true;
    }
    TEST_ASSERT_TRUE(rightAtTargetFirst);
    expectSteeringTarget(g, 7.5f, 30, 15, 300, -150);
}

static void test_steering_arc_to_reverse_changes_targets_but_slews_commands() {
    Rig g(steeringConfig());
    g.d.regs[0x2022] = 10;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kSteer] = 1000;
    g.r.ch[kSpeedKnobChannel] = 2000;
    g.run(2000);
    expectSteeringTarget(g, -5, 90, 100, 900, -1000);
    const size_t transition = g.log.lines.size();
    g.r.ch[kThrottle] = 1230;
    g.run(2600);

    SteeringCommand prev;
    bool sawTransition = false;
    for (size_t i = 0; i < g.log.lines.size(); ++i) {
        SteeringCommand current;
        if (parseSteeringCommand(g.log.lines[i], current) != 8) continue;
        if (i >= transition) {
            TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, current.leftTarget);
            TEST_ASSERT_FLOAT_WITHIN(0.01f, -45.0f, current.rightTarget);
            const float maxStep = kSlewRpmPerSec * (current.ms - prev.ms) / 100.0f + 1.0f;
            TEST_ASSERT_FLOAT_WITHIN(maxStep, prev.leftRaw, current.leftRaw);
            TEST_ASSERT_FLOAT_WITHIN(maxStep, prev.rightRaw, current.rightRaw);
            if (!sawTransition) TEST_ASSERT_TRUE(current.rightRaw < 0);
            sawTransition = true;
        }
        prev = current;
    }
    TEST_ASSERT_TRUE(sawTransition);
    expectSteeringTarget(g, 22.5f, 0, -45, 0, 450);
}

static void test_steering_requires_continuous_overlap_of_both_centered_axes() {
    Rig g(steeringConfig());
    g.bootOnly();
    g.r.ch[kSteer] = 1541;
    g.run(100);
    g.r.ch[kArm] = 2000;
    g.run(600);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    g.r.ch[kThrottle] = 1541;
    g.r.ch[kSteer] = 1460;
    g.run(600);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    g.r.ch[kThrottle] = 1540;
    g.run(450);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    g.run(100);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
}

static void test_steering_restarts_center_timer_on_brief_excursion_or_signal_loss() {
    for (int event : {kThrottle, kSteer, -1, -2}) {
        Rig g(steeringConfig());
        g.bootOnly();
        g.run(400);
        if (event >= 0) g.r.ch[event] = 1541;
        else g.r.st = event == -1 ? RemoteStatus::STALE : RemoteStatus::WAITING;
        g.run(10);  // 短於 50 ms 控制週期，仍須重新計時
        if (event >= 0) g.r.ch[event] = 1500;
        g.r.st = RemoteStatus::RECEIVING;
        g.r.ch[kArm] = 2000;
        g.run(450);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        g.run(100);
        TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    }
}

static void test_steering_disarms_with_frozen_ch4_and_with_stale_then_rearms_from_zero() {
    for (bool stale : {false, true}) {
        Rig g(steeringConfig());
        g.bootOnly();
        g.unlockViaSwitch();
        g.r.ch[kThrottle] = 1770;
        g.r.ch[kSteer] = 2000;
        g.run(1800);
        expectSteeringTarget(g, 15, 30, 0, 30, 0);
        const size_t frameMark = g.t.writes.size();
        const size_t logMark = g.log.lines.size();
        if (stale) g.r.st = RemoteStatus::STALE;
        else g.r.ch[kArm] = 1000;  // CH7 failsafe 生效，CH4 仍保留舊值
        g.r.ch[kThrottle] = 1500;
        g.run(1200);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        TEST_ASSERT_TRUE(g.log.indexOf(",DISARMING", logMark) >= 0);
        if (stale) TEST_ASSERT_TRUE(g.log.has("# T2 STALE observed"));
#ifdef DRIVE_DRYRUN
        const int stop = g.log.indexOf("# DRY W 01 06 20 0E 00 07", logMark);
        const int zero = g.log.indexOf("# DRY W 01 10 20 88 00 02 04 00 00 00 00", logMark);
        TEST_ASSERT_TRUE(zero >= 0 && zero < stop);
        for (size_t i = frameMark; i < g.t.writes.size(); ++i) {
            TEST_ASSERT_EQUAL_STRING("R20ABx4", describe(g.t.writes[i]).c_str());
        }
#else
        expectPrefix(g, frameMark, {"S2088=0,0", "W200E=0007"});
#endif
        g.r.st = RemoteStatus::RECEIVING;
        g.r.ch[kArm] = 2000;
        g.run(100);
        TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
        g.r.ch[kSteer] = 1500;
        g.run(1900);  // 等停機後的取樣結束
        if (stale) {
            g.run(700);
            TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
            g.r.ch[kArm] = 1000;
            g.run(100);
            g.r.ch[kArm] = 2000;
        }
        g.run(700);
        TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
        expectSteeringTarget(g, 0, 0, 0, 0, 0);
    }
}

static void test_steering_logs_append_fields_and_straight_line_keeps_original_format() {
    Rig steering(steeringConfig());
    Rig straight(Rig::realConfig());
    for (Rig* g : {&steering, &straight}) {
        g->bootOnly();
        g->unlockViaSwitch();
        g->r.ch[kSteer] = 1623;
        g->run(1100);
        const bool mixed = g == &steering;
        bool sawRemote = false, sawCommand = false;
        for (const auto& line : g->log.lines) {
            unsigned ms, age, unchanged, throttle, arm, raw;
            char status[16];
            const int fields = std::sscanf(line.c_str(), "R,%u,%15[^,],%u,%u,%u,%u,%u", &ms, status, &age, &unchanged,
                                           &throttle, &arm, &raw);
            if (fields > 0) {
                TEST_ASSERT_EQUAL_INT(mixed ? 7 : 6, fields);
                TEST_ASSERT_EQUAL_UINT(1500, throttle);
                TEST_ASSERT_EQUAL_UINT(2000, arm);
                sawRemote |= !mixed || raw == 1623;
            }
            SteeringCommand c;
            const int commands = parseSteeringCommand(line, c);
            if (commands > 0) {
                TEST_ASSERT_EQUAL_INT(mixed ? 8 : 5, commands);
                TEST_ASSERT_EQUAL_UINT(1500, c.throttle);
                if (!mixed) {
                    TEST_ASSERT_EQUAL_INT(0, c.leftRaw);
                    TEST_ASSERT_EQUAL_INT(0, c.rightRaw);
                }
                sawCommand = true;
            }
        }
        TEST_ASSERT_TRUE(sawRemote && sawCommand);
    }
    // CH4=1623 時右轉比例為 83/360，兩輪向前。D=1，指令取整為左 21、右 −14。
    expectSteeringTarget(steering, 3.4583f, 20.75f, 13.8333f, 21, -14);
}

// 超速判斷：方向換成「油門往上為正」後取絕對值，等於各檔門檻不超速，任何輪、任何方向超過即鎖定。
static void expect_symmetric_overspeed(const FsmConfig& config) {
    struct Case { uint16_t ch3; int16_t threshold01; };
    const Case cases[] = {{1000, 540}, {1010, 550}, {1500, 1080}, {2000, 1200}};
    for (const auto& c : cases) {
        for (int wheel : {0, 1}) {
            for (int sign : {-1, 1}) {
                Rig g(config);
                g.r.ch[kSpeedKnobChannel] = c.ch3;
                g.bootOnly();
                g.unlockViaSwitch();
                auto& speed = wheel == 0 ? g.d.actualVelL : g.d.actualVelR;
                speed = sign * c.threshold01;
                g.run(300);
                TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
                speed = sign * (c.threshold01 + 1);
                g.run(300);
                TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
                TEST_ASSERT_EQUAL(FaultReason::OVERSPEED, g.fsm.faultReason());
                TEST_ASSERT_EQUAL_UINT32(c.threshold01 + 1, g.fsm.faultDetail());
            }
        }
    }
}
static void test_overspeed_is_symmetric_with_real_signs() { expect_symmetric_overspeed(Rig::realConfig()); }
static void test_overspeed_is_symmetric_with_steering() { expect_symmetric_overspeed(steeringConfig()); }

// 用 C 行的斜坡後指令做假回授，讓 live 與 dryrun 都走同一條回授檢查路徑。
static void test_knob_changes_while_moving_with_feedback_following_slew() {
    for (bool arc : {false, true}) {
        Rig g(steeringConfig());
        g.d.regs[0x2022] = 10;
        g.t.responder = [&g](const std::vector<uint8_t>& request) {
            if (describe(request) == "R20ABx4") {
                for (auto it = g.log.lines.rbegin(); it != g.log.lines.rend(); ++it) {
                    SteeringCommand cmd;
                    if (parseSteeringCommand(*it, cmd) != 8) continue;
                    g.d.actualVelL = cmd.leftRaw;
                    g.d.actualVelR = cmd.rightRaw;
                    break;
                }
            }
            return g.d.handle(request);
        };
        g.r.ch[kSpeedKnobChannel] = 2000;
        g.bootOnly();
        g.unlockViaSwitch();
        g.r.ch[kThrottle] = arc ? 1500 : 2000;
        g.r.ch[kSteer] = 1900;
        g.run(2000);
        TEST_ASSERT_EQUAL_INT(arc ? 1000 : 900, g.d.actualVelL);
        struct Change { uint16_t raw; uint32_t holdMs; };
        const Change changes[] = {{1000, 1500}, {2000, 1500}, {1000, 100},
                                  {2000, 50}, {1000, 150}, {1500, 100}, {1000, 1200}};
        for (const auto& change : changes) {
            g.r.ch[kSpeedKnobChannel] = change.raw;
            g.run(change.holdMs);
            TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
        }
        TEST_ASSERT_EQUAL_INT(arc ? 450 : 300, g.d.actualVelL);
    }
}

static void test_lowering_knob_latches_stuck_100_rpm_on_sixth_tick() {
    Rig g(steeringConfig());
    g.d.regs[0x2022] = 10;
    g.r.ch[kSpeedKnobChannel] = 2000;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kSteer] = 1900;
    g.d.actualVelL = 1000;
    g.run(2000);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    expectSteeringTarget(g, 5, 100, 90, 1000, -900);
    const auto logMark = g.log.lines.size();
    SteeringCommand previous;
    for (auto it = g.log.lines.rbegin(); it != g.log.lines.rend(); ++it) {
        if (parseSteeringCommand(*it, previous) == 8) break;
    }
    g.r.ch[kSpeedKnobChannel] = 1000;
    // Rig::run 的步長還包含 mock 通訊耗時。固定發起時間來驗證 50 ms 排程。
    for (uint32_t tick = 1; tick <= 6; ++tick) {
        g.t.now = previous.ms + tick * kControlPeriodMs;
        g.fsm.step();
        if (tick < 6) TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    }
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::OVERSPEED, g.fsm.faultReason());
    TEST_ASSERT_EQUAL_UINT32(1000, g.fsm.faultDetail());

    int ticks = 0;
    SteeringCommand last;
    for (size_t i = logMark; i < g.log.lines.size(); ++i) {
        if (parseSteeringCommand(g.log.lines[i], last) == 8) ++ticks;
    }
    TEST_ASSERT_EQUAL_INT(6, ticks);
    // 連續門檻於約 278 ms 交會，正常 50 ms 取樣在第六個週期鎖定。
    TEST_ASSERT_EQUAL_UINT32(300, last.ms - previous.ms);
#ifdef DRIVE_DRYRUN
    const int emergency = g.log.indexOf("# DRY W 01 06 20 0E 00 05", logMark);
    const int zero = g.log.indexOf("# DRY W 01 10 20 88 00 02 04 00 00 00 00", logMark);
    TEST_ASSERT_TRUE(emergency >= 0 && emergency < zero);
    TEST_ASSERT_TRUE(g.t.driveWrites.empty());
#else
    TEST_ASSERT_TRUE(g.sawFrame("W200E=0005"));
    TEST_ASSERT_EQUAL_STRING("S2088=0,0", describe(g.t.writes.back()).c_str());
#endif
}

#ifndef DRIVE_DRYRUN
// 端到端（只有 live 有真的寫入）：假驅動器的回授跟著寫入值走，油門往上時左右回授都是正的。
static void test_real_signs_end_to_end_feedback_positive_on_both_wheels() {
    Rig g(Rig::realConfig());
    g.d.followTarget = true;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kThrottle] = 2000;
    g.run(2500);  // 0 → 60 r/min 約 1 s
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    TEST_ASSERT_EQUAL_INT16(600, g.d.actualVelL);
    TEST_ASSERT_EQUAL_INT16(-600, g.d.actualVelR);  // 原始回授跟著寫入值（右輪寫 -60）
    TEST_ASSERT_TRUE(g.log.has(",actual_velocity_L,60.0,r/min"));
    TEST_ASSERT_TRUE(g.log.has(",actual_velocity_R,60.0,r/min"));
    TEST_ASSERT_FALSE(g.log.has(",actual_velocity_R,-60.0,r/min"));
}
#endif

#ifdef DRIVE_DRYRUN
// ===================== dryrun 專屬 =====================
static void test_dryrun_never_sends_a_write() {
    Rig g;
    g.d.faultL = 0x0200;  // 未接馬達時 20A5h＝0x0200 為預期
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());   // 故障碼只顯示，不阻擋解鎖
    g.r.ch[kThrottle] = 2000;
    g.run(2500);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());   // 沒有「寫入後預期狀態改變」，所以不會誤判 LATCHED
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    TEST_ASSERT_EQUAL_UINT32(0, countFc(g, 0x06));
    TEST_ASSERT_EQUAL_UINT32(0, countFc(g, 0x10));
    TEST_ASSERT_TRUE(countFc(g, 0x03) > 0);                // 讀取仍走真實唯讀 transport
    TEST_ASSERT_EQUAL_HEX16(0x0000, g.d.statusWord);       // 驅動器狀態沒變
    TEST_ASSERT_TRUE(g.log.has("# would-block: fault 0x0200"));
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 0D 00 03 53 C8"));
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 0E 00 08 E2 0F"));
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 10 20 88 00 02 04 00 3C 00 3C"));   // 60 r/min，左右同值
}
static void test_dryrun_would_block_printed_once_per_code() {
    Rig g;
    g.d.faultL = 0x0200;
    g.bootOnly();
    g.unlockViaSwitch();
    g.run(500);
    TEST_ASSERT_EQUAL_INT(1, g.log.count("# would-block: fault 0x0200"));
}
static void test_dryrun_still_blocks_when_driver_already_enabled() {
    Rig g;
    g.d.statusWord = 0x4040;  // 這是驅動器的真實狀態，不是寫入造成的
    g.bootOnly();
    g.unlockViaSwitch();
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
}
static void test_dryrun_boot_prints_offline_write_without_readback_check() {
    Rig g;
    g.d.regs[0x2000] = 0;
    g.bootOnly();
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 00 01 F4"));
    TEST_ASSERT_TRUE(g.fsm.enabled());                     // 沒有讀回檢查，所以不會因為值沒變而停用
    TEST_ASSERT_EQUAL_HEX16(0, g.d.regs[0x2000]);
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
}
static void test_dryrun_disarm_and_fault_paths_print_only() {
    Rig g;
    g.bootOnly();
    g.unlockViaSwitch();
    g.r.ch[kArm] = 1000;
    g.run(100);
    TEST_ASSERT_EQUAL(DriveState::DISARMED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 0E 00 07 A2 0B"));
    const int stopIdx = g.log.indexOf("# DRY W 01 06 20 0E 00 07 A2 0B");
    const int disarming = g.log.indexOf(",DISARMING");
    TEST_ASSERT_TRUE(disarming >= 0);
    const int zeroIdx = g.log.indexOf("# DRY W 01 10 20 88 00 02 04 00 00 00 00", static_cast<size_t>(disarming));
    TEST_ASSERT_TRUE_MESSAGE(zeroIdx >= 0 && zeroIdx < stopIdx,
                             "正常解除：先 2088h＝0,0 再 200Eh＝0x07");
    g.r.ch[kArm] = 2000;
    g.run(3200);
    TEST_ASSERT_EQUAL(DriveState::ARMED, g.fsm.state());
    g.d.dropAll = true;   // 讀取逾時仍會觸發故障路徑（通訊錯誤在 dryrun 也有效）
    g.run(100);
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_TRUE(g.log.has("# DRY W 01 06 20 0E 00 05 23 CA"));
    TEST_ASSERT_EQUAL_UINT32(0, g.t.driveWrites.size());
    TEST_ASSERT_EQUAL_UINT32(0, countFc(g, 0x06) + countFc(g, 0x10));
}
static void test_dryrun_rejected_still_latches() {
    Rig g;
    g.bootOnly();
    g.unlockViaSwitch();
    g.link.setLimitRaw(5);
    g.r.ch[kThrottle] = 2000;
    g.run(600);
    TEST_ASSERT_EQUAL(DriveState::LATCHED, g.fsm.state());
    TEST_ASSERT_EQUAL(FaultReason::REJECTED, g.fsm.faultReason());
}
#endif

void run_fsm_tests() {
    RUN_TEST(test_boot_sequence_and_state);
    RUN_TEST(test_boot_probes_only_slave_1);
    RUN_TEST(test_boot_probe_recovers_from_first_timeout_before_boot_stop);
    RUN_TEST(test_boot_probe_timeout_logs_each_attempt_and_respects_budget);
    RUN_TEST(test_boot_probe_tx_failure_latches_without_retry);
    RUN_TEST(test_boot_leaves_2000h_alone_when_in_range);
    RUN_TEST(test_boot_disables_on_bad_2022h);
    RUN_TEST(test_boot_disables_when_2022h_unreadable);
    RUN_TEST(test_boot_disables_when_2008h_below_limit);
    RUN_TEST(test_boot_resolution_A);
    RUN_TEST(test_unset_channels_never_arm);
    RUN_TEST(test_swa_already_on_at_boot_does_not_unlock);
    RUN_TEST(test_throttle_must_be_centered_for_half_a_second);
    RUN_TEST(test_throttle_leaving_center_restarts_the_timer);
    RUN_TEST(test_no_unlock_unless_receiving);
    RUN_TEST(test_no_unlock_when_driver_enabled_already);
    RUN_TEST(test_status_alarm_passes_in_dryrun_and_blocks_in_live);
    RUN_TEST(test_status_locked_estop_and_mixed_block_in_both_configs);
    RUN_TEST(test_blocked_status_retries_once_per_second_and_prints_once);
    RUN_TEST(test_switch_cycle_shows_the_blocked_reason_again);
    RUN_TEST(test_no_unlock_without_failsafe_verification);
    RUN_TEST(test_comm_error_while_checking_unlock_latches);
#ifndef DRIVE_DRYRUN
    RUN_TEST(test_boot_writes_500_when_2000h_is_zero_or_too_large);
    RUN_TEST(test_unlock_sequence_frames);
    RUN_TEST(test_armed_cycle_frames);
    RUN_TEST(test_slew_to_limit_at_3_rpm_per_50ms_and_keepalive);
    RUN_TEST(test_reverse_and_resolution_A);
    RUN_TEST(test_swa_off_disarms_in_documented_order);
    RUN_TEST(test_stale_disarms_and_requires_swa_to_be_seen_off);
    RUN_TEST(test_live_driver_fault_blocks_unlock);
    RUN_TEST(test_arming_fails_if_enable_did_not_take_effect);
    RUN_TEST(test_arming_fails_when_status_not_enabled_afterwards);
#endif
    RUN_TEST(test_waiting_status_also_disarms);
    RUN_TEST(test_arming_and_both_disarm_paths_always_log_write_t_lines);
    RUN_TEST(test_stop_feedback_reads_60_blocks_and_reports_each_not_reached_once);
    RUN_TEST(test_stop_feedback_records_first_threshold_crossing_and_blocks_rearming);
    RUN_TEST(test_stop_feedback_read_error_latches_with_no_further_requests);
#ifndef DRIVE_DRYRUN
    RUN_TEST(test_driver_fault_left_or_right_stops);
    RUN_TEST(test_comm_timeout_stops);
    RUN_TEST(test_exception_reply_stops);
    RUN_TEST(test_write_mismatch_stops);
    RUN_TEST(test_overspeed_over_limit_factor_stops_and_boundary_does_not);
    RUN_TEST(test_rejected_request_stops_and_emergency_still_goes_out);
    RUN_TEST(test_tx_fail_stops);
    RUN_TEST(test_driver_fault_while_disarmed_is_ignored_until_unlock_attempt);
    RUN_TEST(test_motion_stops_when_comm_dies_even_if_emergency_fails);
#endif
    RUN_TEST(test_no_frame_outside_the_whitelist_and_never_0x06_clear);
    RUN_TEST(test_state_names);
    RUN_TEST(test_real_signs_are_left_plus_and_right_minus);
    RUN_TEST(test_real_signs_write_right_wheel_reversed);
    RUN_TEST(test_real_signs_normalize_feedback_in_d_lines);
    RUN_TEST(test_steering_maps_deadband_and_turns_both_ways_in_forward_and_reverse);
    RUN_TEST(test_arc_turns_mirror_at_full_and_half_throw_and_cap_each_wheel);
    RUN_TEST(test_invalid_speed_knob_disarms_without_using_a_higher_threshold);
    RUN_TEST(test_invalid_speed_knob_blocks_arming);
    RUN_TEST(test_knob_changes_both_arc_targets_but_preserves_slew_and_cap);
    RUN_TEST(test_steer_mode_logs_edges_only_while_armed_and_receiving);
    RUN_TEST(test_knob_limits_straight_and_single_wheel_throttle);
    RUN_TEST(test_steering_each_wheel_slews_and_holds_its_own_target);
    RUN_TEST(test_steering_arc_to_reverse_changes_targets_but_slews_commands);
    RUN_TEST(test_steering_requires_continuous_overlap_of_both_centered_axes);
    RUN_TEST(test_steering_restarts_center_timer_on_brief_excursion_or_signal_loss);
    RUN_TEST(test_steering_disarms_with_frozen_ch4_and_with_stale_then_rearms_from_zero);
    RUN_TEST(test_steering_logs_append_fields_and_straight_line_keeps_original_format);
    RUN_TEST(test_overspeed_is_symmetric_with_steering);
    RUN_TEST(test_overspeed_is_symmetric_with_real_signs);
    RUN_TEST(test_knob_changes_while_moving_with_feedback_following_slew);
    RUN_TEST(test_lowering_knob_latches_stuck_100_rpm_on_sixth_tick);
#ifndef DRIVE_DRYRUN
    RUN_TEST(test_real_signs_end_to_end_feedback_positive_on_both_wheels);
#endif
#ifdef DRIVE_DRYRUN
    RUN_TEST(test_dryrun_never_sends_a_write);
    RUN_TEST(test_dryrun_would_block_printed_once_per_code);
    RUN_TEST(test_dryrun_still_blocks_when_driver_already_enabled);
    RUN_TEST(test_dryrun_boot_prints_offline_write_without_readback_check);
    RUN_TEST(test_dryrun_disarm_and_fault_paths_print_only);
    RUN_TEST(test_dryrun_rejected_still_latches);
#endif
}
