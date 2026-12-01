package com.pico.handenhance;

import java.util.ArrayList;
import java.util.List;

/** Parsed QHS1 status payload. */
final class StatusSnapshot {
    boolean daemonReachable = true;
    boolean connecting = false;
    boolean serviceAlive = false;
    String servicePid = "";
    String serviceStartTime = "";
    boolean runtimeFresh = false;
    String enableVal = "";
    String detIntervalVal = "";
    String mmEnableVal = "";
    String mmSuppressVal = "";
    String mmSuppressCmVal = "";
    String activeInputDevice = "";
    boolean origLibExists = false;
    boolean mmLayerInstalled = false;
    boolean hasLogs = false;
    String activeBackend = "";
    String desiredBackend = "";
    String runtimeState = "";
    String pid = "";
    String startTime = "";
    String questReady = "";
    String questDegraded = "";
    String stockReady = "";
    String stockInitializing = "";
    String stockFailed = "";
    String rtDetInterval = "";
    String lastResetApplied = "";
    String lastRetryApplied = "";
    String controllerMode = "";
    long switchGen = -1L;
    final List<String> logLines = new ArrayList<>();
    String message = "";

    static StatusSnapshot unreachable(String reason) {
        StatusSnapshot s = new StatusSnapshot();
        s.daemonReachable = false;
        s.message = (reason == null || reason.isEmpty())
                ? "后台控制守护进程未响应（请确认 Magisk 模块已启用）"
                : reason;
        return s;
    }

    static StatusSnapshot connecting() {
        StatusSnapshot s = unreachable("正在连接后台守护进程…");
        s.connecting = true;
        return s;
    }
}
