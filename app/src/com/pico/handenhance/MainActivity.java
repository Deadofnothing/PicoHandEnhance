package com.pico.handenhance;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicLong;

/**
 * Rootless companion UI for Quest 2 v2.10.0 HTA <-> Stock PICO hand tracking hot-switch.
 * Uses only app-sandbox file mailbox IPC (QHS1 protocol); requires NO root permission,
 * NO su/ProcessBuilder execution, and NO network permissions.
 */
public class MainActivity extends Activity {

    private static final String QUEST = "QUEST";
    private static final String STOCK = "STOCK";
    private static final String[] CM_VALUES = {"10", "13", "16", "20"};

    private final ExecutorService executor = Executors.newSingleThreadExecutor();
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final SimpleDateFormat clock = new SimpleDateFormat("HH:mm:ss", Locale.US);
    private static final AtomicLong ACTION_TOKEN_SEQ = new AtomicLong(0L);
    private final AtomicLong activeOpGen = new AtomicLong(0L);
    private volatile boolean destroyed = false;
    private volatile boolean allowQuestCancel = false;
    private volatile boolean restartingService = false;
    private boolean resumed = false;
    private boolean statusPollInFlight = false;
    private String lastLogRefreshClock = "";

    private MailboxClient mailbox;
    private StatusSnapshot last = StatusSnapshot.connecting();
    private boolean busy = false;

    private static String nextActionToken() {
        long ms = Math.max(1L, System.currentTimeMillis());
        long seq = ACTION_TOKEN_SEQ.incrementAndGet() % 1000L;
        return String.valueOf(ms * 1000L + seq);
    }

    private final Runnable autoSyncRunnable = () -> {
        if (!destroyed && resumed && !busy && !restartingService && !statusPollInFlight) {
            refreshStatusFast();
        }
    };

    private AmbientView ambient;
    private LinearLayout headerPill;
    private StatusDot headerDot;
    private TextView headerState;
    private ActionButton btnRefresh;

    private Pill chipPid;
    private Pill chipRuntime;
    private Pill chipInput;
    private Pill chipCtrl;
    private Pill chipLib;

    private EngineOption optQuest;
    private EngineOption optStock;
    private LinearLayout engineBanner;
    private TextView engineBannerText;

    private SegmentedControl detControl;
    private TextView detDesc;
    private TextView detMeta;

    private Pill mmBadge;
    private TextView mmMeta;
    private ToggleRow mmEnableRow;
    private ToggleRow mmSuppressRow;
    private SegmentedControl mmCmControl;
    private TextView mmCmMeta;

    private ActionButton btnReset;
    private TextView resetMeta;
    private ActionButton btnRetry;
    private TextView retryMeta;
    private ActionButton btnRestart;

    private LinearLayout logList;
    private StatusDot logDot;
    private TextView logState;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        mailbox = new MailboxClient(this);
        setContentView(buildContentView());
        applySnapshot(last);
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        if (!busy && !statusPollInFlight) {
            refreshStatus(false);
        } else {
            scheduleAutoSync();
        }
    }

    @Override
    protected void onPause() {
        resumed = false;
        mainHandler.removeCallbacks(autoSyncRunnable);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        destroyed = true;
        resumed = false;
        mailbox.close();
        mainHandler.removeCallbacksAndMessages(null);
        executor.shutdownNow();
        super.onDestroy();
    }

    private void scheduleAutoSync() {
        mainHandler.removeCallbacks(autoSyncRunnable);
        if (destroyed || !resumed) return;
        StatusSnapshot s = last;
        boolean fresh = s != null && s.serviceAlive && s.runtimeFresh;
        boolean requestedQuest = s == null || !"0".equals(s.enableVal);
        boolean activeQuest = (fresh && !s.activeBackend.isEmpty())
                ? QUEST.equals(s.activeBackend)
                : requestedQuest;
        boolean stockLoading = fresh && "1".equals(s.stockInitializing);
        boolean mismatch = fresh && !s.activeBackend.isEmpty() && (activeQuest != requestedQuest);
        long delayMs = (!fresh || mismatch || stockLoading) ? 1500L : 4000L;
        mainHandler.postDelayed(autoSyncRunnable, delayMs);
    }

    // ------------------------------------------------------------------ layout

    private View buildContentView() {
        FrameLayout frame = new FrameLayout(this);
        ambient = new AmbientView(this);
        frame.addView(ambient, new FrameLayout.LayoutParams(-1, -1));

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        frame.addView(scroll, new FrameLayout.LayoutParams(-1, -1));

        FrameLayout center = new FrameLayout(this);
        scroll.addView(center, new ViewGroup.LayoutParams(-1, -2));

        MaxWidthLinearLayout col = new MaxWidthLinearLayout(this, 1040);
        col.setPadding(dp(32), dp(30), dp(32), dp(32));
        center.addView(col, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER_HORIZONTAL));

        col.addView(buildHeader(), matchWrap(0));
        col.addView(buildChips(), matchWrap(18));

        col.addView(sectionLabel("手部追踪引擎", "点击卡片即可 1 帧热切，无需重启服务"), matchWrap(36));
        col.addView(buildEngineSwitcher(), matchWrap(14));
        col.addView(buildEngineBanner(), matchWrap(12));
        col.addView(buildDetCard(), matchWrap(14));

        col.addView(sectionLabel("标准 OpenXR 多模态", "XR_META_simultaneous_hands_and_controllers"), matchWrap(36));
        col.addView(buildMultimodalCard(), matchWrap(14));

        col.addView(sectionLabel("维护与诊断", "仅在手追异常时使用"), matchWrap(36));
        col.addView(buildMaintenanceCard(), matchWrap(14));
        col.addView(buildLogCard(), matchWrap(14));

        TextView footer = Ui.text(this, "免 Root · 零权限 · 设备加密沙盒邮箱 QHS1", 12.5f, Ui.TEXT_3, Ui.REGULAR);
        footer.setGravity(Gravity.CENTER);
        footer.setLetterSpacing(0.04f);
        col.addView(footer, matchWrap(30));
        return frame;
    }

    private View buildHeader() {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);

        FrameLayout logo = new FrameLayout(this);
        logo.setBackground(Ui.rounded(Ui.SURFACE, Ui.alpha(Ui.ACCENT, 0x48), dpf(16), Math.max(1, dp(1))));
        ImageView iv = new ImageView(this);
        iv.setImageDrawable(new Glyph(Glyph.HAND_ORBIT, dp(34), Ui.TEXT_1, Ui.ACCENT));
        logo.addView(iv, new FrameLayout.LayoutParams(dp(34), dp(34), Gravity.CENTER));
        row.addView(logo, new LinearLayout.LayoutParams(dp(54), dp(54)));

        LinearLayout titles = new LinearLayout(this);
        titles.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, -2, 1f);
        tlp.leftMargin = dp(16);
        row.addView(titles, tlp);
        TextView title = Ui.text(this, "PicoHandEnhance", 27, Ui.TEXT_1, Ui.SERIF);
        title.setSingleLine(true);
        title.setEllipsize(TextUtils.TruncateAt.END);
        titles.addView(title);
        TextView sub = Ui.text(this, "Quest 2 HTA  ⇄  PICO 原厂手追", 14, Ui.TEXT_2, Ui.REGULAR);
        sub.setSingleLine(true);
        sub.setEllipsize(TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(-2, -2);
        slp.topMargin = dp(2);
        titles.addView(sub, slp);

        headerPill = new LinearLayout(this);
        headerPill.setOrientation(LinearLayout.HORIZONTAL);
        headerPill.setGravity(Gravity.CENTER_VERTICAL);
        headerPill.setMinimumHeight(dp(44));
        headerPill.setPadding(dp(12), dp(8), dp(16), dp(8));
        headerDot = new StatusDot(this, 18);
        headerPill.addView(headerDot);
        headerState = Ui.text(this, "", 15, Ui.TEXT_1, Ui.MEDIUM);
        headerState.setSingleLine(true);
        LinearLayout.LayoutParams hsl = new LinearLayout.LayoutParams(-2, -2);
        hsl.leftMargin = dp(7);
        headerPill.addView(headerState, hsl);
        LinearLayout.LayoutParams hplp = new LinearLayout.LayoutParams(-2, -2);
        hplp.leftMargin = dp(12);
        row.addView(headerPill, hplp);

        btnRefresh = new ActionButton(this, Glyph.REFRESH, "刷新", ActionButton.SECONDARY);
        btnRefresh.setOnClickListener(v -> refreshStatus(true));
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(-2, -2);
        blp.leftMargin = dp(10);
        row.addView(btnRefresh, blp);
        return row;
    }

    private View buildChips() {
        FlowLayout flow = new FlowLayout(this, 8, 8);
        chipPid = new Pill(this, true, true);
        chipRuntime = new Pill(this, false, true);
        chipInput = new Pill(this, false, true);
        chipCtrl = new Pill(this, false, true);
        chipLib = new Pill(this, false, true);
        flow.addView(chipPid);
        flow.addView(chipRuntime);
        flow.addView(chipInput);
        flow.addView(chipCtrl);
        flow.addView(chipLib);
        chipCtrl.setVisibility(View.GONE);
        return flow;
    }

    private View buildEngineSwitcher() {
        ResponsiveRow row = new ResponsiveRow(this, 560, 14, 1f, 1f);
        optQuest = new EngineOption(this, Glyph.HAND,
                "Quest 2 手追", "HTA v2.10.0 · enable=1", "HTA 60 FPS · 1 帧热切");
        optStock = new EngineOption(this, Glyph.CHIP,
                "PICO 原厂手追", "pvrtrackingservice · enable=0", "原厂 SNPE 引擎 · 首次切换后台冷加载");
        optQuest.setOnClickListener(v -> onEngineClicked(true));
        optStock.setOnClickListener(v -> onEngineClicked(false));
        row.addView(optQuest, new LinearLayout.LayoutParams(-1, -1));
        row.addView(optStock, new LinearLayout.LayoutParams(-1, -1));
        return row;
    }

    private View buildEngineBanner() {
        engineBanner = new LinearLayout(this);
        engineBanner.setOrientation(LinearLayout.HORIZONTAL);
        engineBanner.setGravity(Gravity.CENTER_VERTICAL);
        engineBanner.setPadding(dp(16), dp(13), dp(18), dp(13));
        ImageView iv = new ImageView(this);
        iv.setImageDrawable(new Glyph(Glyph.PULSE, dp(20), Ui.AMBER));
        engineBanner.addView(iv, new LinearLayout.LayoutParams(dp(20), dp(20)));
        engineBannerText = Ui.text(this, "", 14.5f, Ui.TEXT_1, Ui.REGULAR);
        engineBannerText.setLineSpacing(dpf(2), 1f);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, -2, 1f);
        lp.leftMargin = dp(12);
        engineBanner.addView(engineBannerText, lp);
        engineBanner.setVisibility(View.GONE);
        return engineBanner;
    }

    private View buildDetCard() {
        LinearLayout card = card();
        detMeta = Ui.text(this, "", 12.5f, Ui.TEXT_3, Ui.MONO);
        card.addView(cardHeader(Glyph.GAUGE, "检测频率", detMeta, null), matchWrap(0));

        detDesc = Ui.text(this, "", 14, Ui.TEXT_2, Ui.REGULAR);
        detDesc.setLineSpacing(dpf(3), 1f);
        detDesc.setMinLines(2);
        card.addView(detDesc, matchWrap(14));

        detControl = new SegmentedControl(this,
                new String[]{"1", "2", "3", "4", "5", "6"},
                new String[]{"逐帧", "每 2 帧", "默认", "每 4 帧", "每 5 帧", "每 6 帧"},
                this::onDetSegmentClicked);
        card.addView(detControl, matchWrap(16));
        return card;
    }

    private View buildMultimodalCard() {
        LinearLayout card = card();
        mmMeta = Ui.text(this, "", 12.5f, Ui.TEXT_3, Ui.MONO);
        mmBadge = new Pill(this, false, false);
        card.addView(cardHeader(Glyph.LAYERS, "多模态扩展层", mmMeta, mmBadge), matchWrap(0));

        card.addView(Ui.divider(this), hairline(18));
        mmEnableRow = new ToggleRow(this, "多模态扩展开关",
                "让支持标准多模态的 OpenXR 应用同时追踪裸手与手柄（下次启动 OpenXR 应用生效）。",
                on -> onMmToggle(MailboxClient.ACTION_SET_MM_ENABLE, on, mmEnableRow,
                        "已开启多模态扩展（下次启动 OpenXR 应用生效）",
                        "已关闭多模态扩展（下次启动 OpenXR 应用旁路）"));
        card.addView(mmEnableRow, bleed(6));

        card.addView(Ui.divider(this), hairline(6));
        mmSuppressRow = new ToggleRow(this, "握柄手防鬼手抑制",
                "手握手柄时，抑制手柄附近误识别出的多余手部。",
                on -> onMmToggle(MailboxClient.ACTION_SET_MM_SUPPRESS, on, mmSuppressRow,
                        "已开启握柄手防鬼手抑制", "已关闭握柄手防鬼手抑制"));
        card.addView(mmSuppressRow, bleed(6));

        card.addView(Ui.divider(this), hairline(6));
        LinearLayout cmHead = new LinearLayout(this);
        cmHead.setOrientation(LinearLayout.HORIZONTAL);
        cmHead.setGravity(Gravity.CENTER_VERTICAL);
        cmHead.addView(Ui.text(this, "抑制触发距离", 16, Ui.TEXT_1, Ui.MEDIUM),
                new LinearLayout.LayoutParams(0, -2, 1f));
        mmCmMeta = Ui.text(this, "", 12.5f, Ui.TEXT_3, Ui.MONO);
        cmHead.addView(mmCmMeta);
        card.addView(cmHead, matchWrap(18));
        TextView cmDesc = Ui.text(this, "手部与手柄距离小于该值时视为正在握持，并启用抑制。",
                13.5f, Ui.TEXT_2, Ui.REGULAR);
        card.addView(cmDesc, matchWrap(3));
        mmCmControl = new SegmentedControl(this,
                new String[]{"10 cm", "13 cm", "16 cm", "20 cm"}, null,
                this::onMmCmSegmentClicked);
        card.addView(mmCmControl, matchWrap(14));
        return card;
    }

    private View buildMaintenanceCard() {
        LinearLayout card = card();
        card.setPadding(dp(22), dp(10), dp(22), dp(10));

        resetMeta = Ui.text(this, "上次重置：本次会话未执行", 12.5f, Ui.TEXT_3, Ui.MONO);
        btnReset = new ActionButton(this, Glyph.CALIBRATE, "重置", ActionButton.SECONDARY);
        btnReset.setOnClickListener(v -> onResetClicked());
        card.addView(maintenanceRow(Glyph.CALIBRATE, Ui.NEUTRAL, "重置时序 / 手尺",
                "清除自适应手形尺寸与时间戳对齐。手部比例异常、漂移或抖动时使用。",
                resetMeta, btnReset), matchWrap(0));

        card.addView(Ui.divider(this), hairline(0));
        retryMeta = Ui.text(this, "上次重试：本次会话未执行", 12.5f, Ui.TEXT_3, Ui.MONO);
        btnRetry = new ActionButton(this, Glyph.RETRY, "重试", ActionButton.SECONDARY);
        btnRetry.setOnClickListener(v -> onRetryClicked());
        card.addView(maintenanceRow(Glyph.RETRY, Ui.NEUTRAL, "重试后端",
                "重新加载失败或已降级的手追引擎，无需重启服务。",
                retryMeta, btnRetry), matchWrap(0));

        card.addView(Ui.divider(this), hairline(0));
        btnRestart = new ActionButton(this, Glyph.POWER, "重启服务…", ActionButton.DANGER);
        btnRestart.setOnClickListener(v -> showRestartConfirmDialog());
        card.addView(maintenanceRow(Glyph.POWER, Ui.DANGER, "重启追踪服务",
                "pvrtrackingservice · 中断 6DoF 与手追约 2~3 秒，仅在异常时使用。",
                null, btnRestart), matchWrap(0));
        return card;
    }

    private View maintenanceRow(int glyph, int tone, String title, String desc, TextView meta, ActionButton button) {
        ResponsiveRow row = new ResponsiveRow(this, 560, 14, 1f, 0f);
        row.setPadding(0, dp(14), 0, dp(14));

        LinearLayout info = new LinearLayout(this);
        info.setOrientation(LinearLayout.HORIZONTAL);
        info.setGravity(Gravity.CENTER_VERTICAL);
        info.addView(iconTile(glyph, tone, 40, 20));
        LinearLayout text = new LinearLayout(this);
        text.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, -2, 1f);
        tlp.leftMargin = dp(14);
        info.addView(text, tlp);
        text.addView(Ui.text(this, title, 16, Ui.TEXT_1, Ui.MEDIUM));
        TextView d = Ui.text(this, desc, 13.5f, Ui.TEXT_2, Ui.REGULAR);
        d.setLineSpacing(dpf(2), 1f);
        text.addView(d, matchWrap(2));
        if (meta != null) {
            meta.setSingleLine(true);
            meta.setEllipsize(TextUtils.TruncateAt.END);
            text.addView(meta, matchWrap(4));
        }
        row.addView(info, new LinearLayout.LayoutParams(-1, -2));

        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(-2, -2);
        blp.gravity = Gravity.CENTER_VERTICAL;
        button.setMinimumWidth(dp(132));
        row.addView(button, blp);
        return row;
    }

    private View buildLogCard() {
        LinearLayout card = card();

        LinearLayout head = new LinearLayout(this);
        head.setOrientation(LinearLayout.HORIZONTAL);
        head.setGravity(Gravity.CENTER_VERTICAL);
        card.addView(head, matchWrap(0));

        LinearLayout titleBlock = cardHeader(Glyph.TERMINAL, "运行日志",
                Ui.text(this, "QuestHandTracking · logcat 最近日志", 12.5f, Ui.TEXT_3, Ui.MONO), null);
        head.addView(titleBlock, new LinearLayout.LayoutParams(0, -2, 1f));

        LinearLayout state = new LinearLayout(this);
        state.setOrientation(LinearLayout.HORIZONTAL);
        state.setGravity(Gravity.CENTER_VERTICAL);
        logDot = new StatusDot(this, 14);
        state.addView(logDot);
        logState = Ui.text(this, "", 12.5f, Ui.TEXT_3, Ui.MONO);
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(-2, -2);
        slp.leftMargin = dp(4);
        state.addView(logState, slp);
        LinearLayout.LayoutParams stateLp = new LinearLayout.LayoutParams(-2, -2);
        stateLp.leftMargin = dp(12);
        head.addView(state, stateLp);

        logList = new LinearLayout(this);
        logList.setOrientation(LinearLayout.VERTICAL);
        logList.setPadding(dp(16), dp(10), dp(16), dp(10));
        logList.setMinimumHeight(dp(132));
        logList.setBackground(Ui.rounded(Ui.INSET, Ui.INSET_STROKE, dpf(12), Math.max(1, dp(1))));
        card.addView(logList, matchWrap(16));
        return card;
    }

    private LinearLayout card() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(22), dp(20), dp(22), dp(22));
        card.setBackground(Ui.card(this));
        return card;
    }

    private LinearLayout cardHeader(int glyph, String title, TextView meta, View trailing) {
        LinearLayout head = new LinearLayout(this);
        head.setOrientation(LinearLayout.HORIZONTAL);
        head.setGravity(Gravity.CENTER_VERTICAL);
        head.addView(iconTile(glyph, Ui.NEUTRAL, 40, 20));
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, -2, 1f);
        lp.leftMargin = dp(14);
        head.addView(col, lp);
        col.addView(Ui.text(this, title, 17, Ui.TEXT_1, Ui.MEDIUM));
        meta.setSingleLine(true);
        meta.setEllipsize(TextUtils.TruncateAt.END);
        col.addView(meta, matchWrap(2));
        if (trailing != null) {
            LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(-2, -2);
            tlp.leftMargin = dp(12);
            head.addView(trailing, tlp);
        }
        return head;
    }

    private View iconTile(int glyph, int tone, int sizeDp, int iconDp) {
        FrameLayout tile = new FrameLayout(this);
        boolean neutral = tone == Ui.NEUTRAL;
        tile.setBackground(neutral
                ? Ui.rounded(Ui.INSET, Ui.INSET_STROKE, dpf(sizeDp * 0.3f), Math.max(1, dp(1)))
                : Ui.tile(this, tone, sizeDp * 0.3f));
        ImageView iv = new ImageView(this);
        iv.setImageDrawable(new Glyph(glyph, dp(iconDp),
                neutral ? Ui.TEXT_2 : Ui.soft(tone, 0.25f),
                neutral ? Ui.ACCENT : tone));
        tile.addView(iv, new FrameLayout.LayoutParams(dp(iconDp), dp(iconDp), Gravity.CENTER));
        tile.setLayoutParams(new LinearLayout.LayoutParams(dp(sizeDp), dp(sizeDp)));
        return tile;
    }

    private View sectionLabel(String title, String hint) {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(4), 0, dp(4), 0);
        col.addView(Ui.text(this, title, 22, Ui.TEXT_1, Ui.SERIF));
        if (hint != null) {
            TextView h = Ui.text(this, hint, 13, Ui.TEXT_3, Ui.REGULAR);
            h.setSingleLine(true);
            h.setEllipsize(TextUtils.TruncateAt.END);
            col.addView(h, matchWrap(3));
        }
        return col;
    }

    // ----------------------------------------------------------------- actions

    private void onEngineClicked(boolean wantQuest) {
        if (restartingService) {
            return;
        }
        if (busy) {
            // Latest-wins: any rapid engine click immediately supersedes the in-flight switch.
            final boolean cancellingColdLoad = wantQuest && allowQuestCancel;
            allowQuestCancel = false;
            markEnginePending(wantQuest);
            runMailboxAction(MailboxClient.ACTION_SET_ENABLE,
                    wantQuest ? "1" : "0",
                    wantQuest ? QUEST : STOCK,
                    false,
                    cancellingColdLoad
                            ? "已取消原厂加载并保持 Quest 2 手追"
                            : (wantQuest
                                    ? "已切换至 Quest 2 手追（运行时已确认）"
                                    : "已切回 PICO 原厂手追（运行时已确认）"));
            return;
        }
        StatusSnapshot s = last;
        if (!s.daemonReachable) {
            refreshStatus(true);
            return;
        }
        boolean fresh = s.serviceAlive && s.runtimeFresh;
        boolean stockLoading = fresh && "1".equals(s.stockInitializing);
        boolean stockFailed = fresh && "1".equals(s.stockFailed);
        boolean degraded = fresh && "1".equals(s.questDegraded);
        boolean requestedQuest = !"0".equals(s.enableVal);
        boolean activeQuest = (fresh && !s.activeBackend.isEmpty())
                ? QUEST.equals(s.activeBackend)
                : requestedQuest;
        boolean desiredMatches = s.desiredBackend.isEmpty()
                || (wantQuest ? QUEST.equals(s.desiredBackend) : STOCK.equals(s.desiredBackend));
        if (!wantQuest && stockLoading && !requestedQuest) {
            showToast("正在后台加载原厂手追引擎，完成后会自动切换");
            return;
        }
        boolean needsRetry = (!wantQuest && stockFailed) || (wantQuest && degraded);
        if (!needsRetry && fresh && desiredMatches
                && wantQuest == activeQuest && wantQuest == requestedQuest && !stockLoading) {
            showToast(wantQuest ? "当前已在使用 Quest 2 手追" : "当前已在使用 PICO 原厂手追");
            refreshStatusFast();
            return;
        }
        final String nextVal = wantQuest ? "1" : "0";
        final String expectedBackend = wantQuest ? QUEST : STOCK;
        markEnginePending(wantQuest);
        runMailboxAction(MailboxClient.ACTION_SET_ENABLE, nextVal, expectedBackend, needsRetry,
                wantQuest
                        ? "已切换至 Quest 2 手追（运行时已确认）"
                        : "已切回 PICO 原厂手追（运行时已确认）");
    }

    private void onDetSegmentClicked(int index) {
        if (busy) return;
        final String nextVal = String.valueOf(index + 1);
        String cur = last.detIntervalVal.isEmpty() ? "3" : last.detIntervalVal;
        if (last.daemonReachable && nextVal.equals(cur)) {
            return;
        }
        detControl.setSelectedIndex(index);
        runMailboxAction(MailboxClient.ACTION_SET_DET_INTERVAL, nextVal, null, false,
                "1".equals(nextVal)
                        ? "检测频率已设为逐帧 (1)"
                        : "检测频率已设为每 " + nextVal + " 帧 (" + nextVal + ")");
    }

    private void onMmToggle(String action, boolean wantOn, ToggleRow row, String onToast, String offToast) {
        if (busy) return;
        if (!last.daemonReachable) {
            refreshStatus(true);
            return;
        }
        row.setChecked(wantOn, true);
        runMailboxAction(action, wantOn ? "1" : "0", null, false, wantOn ? onToast : offToast);
    }

    private void onMmCmSegmentClicked(int index) {
        if (busy) return;
        final String nextVal = CM_VALUES[index];
        String cur = last.mmSuppressCmVal.isEmpty() ? "13" : last.mmSuppressCmVal;
        if (last.daemonReachable && nextVal.equals(cur)) {
            return;
        }
        mmCmControl.setSelectedIndex(index);
        runMailboxAction(MailboxClient.ACTION_SET_MM_SUPPRESS_CM, nextVal, null, false,
                "抑制触发距离已设为 " + nextVal + " cm");
    }

    private void onResetClicked() {
        if (busy) return;
        String tok = nextActionToken();
        resetMeta.setText("重置请求已提交 · tok=" + tok + "（等待服务确认…）");
        runMailboxAction(MailboxClient.ACTION_RESET_CALIB, tok, null, false,
                "已重置时序与手尺（运行时已确认）");
    }

    private void onRetryClicked() {
        if (busy) return;
        String tok = nextActionToken();
        retryMeta.setText("重试请求已提交 · tok=" + tok + "（等待服务确认…）");
        runMailboxAction(MailboxClient.ACTION_RETRY_BACKEND, tok, null, false,
                "已重试后端加载（运行时已确认）");
    }

    private void showRestartConfirmDialog() {
        if (busy) return;
        new ConfirmDialog(this, "确认重启追踪服务？",
                "重启 pvrtrackingservice 会短暂中断 6DoF 定位与手追约 2~3 秒。\n\n"
                        + "日常切换 Quest / 原厂手追无需重启服务，确认继续吗？",
                "确认重启", this::restartTrackingService).show();
    }

    private boolean sleepInterruptible(long totalMs, long opGen) {
        long until = SystemClock.elapsedRealtime() + totalMs;
        while (SystemClock.elapsedRealtime() < until && !destroyed && activeOpGen.get() == opGen) {
            long rem = Math.min(50L, until - SystemClock.elapsedRealtime());
            if (rem <= 0L) break;
            try {
                Thread.sleep(rem);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
                return false;
            }
        }
        return !destroyed && activeOpGen.get() == opGen;
    }

    private void runMailboxAction(final String action,
                                  final String arg,
                                  final String expectedBackend,
                                  final boolean needsRetry,
                                  final String successToast) {
        final long opGen = activeOpGen.incrementAndGet();
        allowQuestCancel = false;
        setControlsEnabled(false, expectedBackend != null);
        executor.execute(() -> {
            if (destroyed || activeOpGen.get() != opGen) return;

            StatusSnapshot preSnap = mailbox.readStatusFast();
            if (destroyed || activeOpGen.get() != opGen) return;
            final boolean expectGenAdvance = expectedBackend != null
                    && preSnap.serviceAlive && preSnap.runtimeFresh
                    && !expectedBackend.equals(preSnap.activeBackend);
            final long preGen = (preSnap.serviceAlive && preSnap.runtimeFresh) ? preSnap.switchGen : -1L;
            final String prePid = (preSnap.serviceAlive && preSnap.runtimeFresh) ? preSnap.servicePid : "";
            final String preStart = (preSnap.serviceAlive && preSnap.runtimeFresh) ? preSnap.serviceStartTime : "";

            // Derive retry necessity from live preSnap so rapid superseding clicks never drop a required retry.
            final boolean dynamicNeedsRetry = needsRetry || (expectedBackend != null
                    && preSnap.serviceAlive && preSnap.runtimeFresh
                    && ((STOCK.equals(expectedBackend) && "1".equals(preSnap.stockFailed))
                        || (QUEST.equals(expectedBackend) && "1".equals(preSnap.questDegraded))));
            if (dynamicNeedsRetry) {
                String retryTok = nextActionToken();
                MailboxClient.Reply retryRes = mailbox.send(
                        MailboxClient.ACTION_RETRY_BACKEND, retryTok, 4000L);
                if (destroyed || activeOpGen.get() != opGen) return;
                if (retryRes.exitCode != 0) {
                    StatusSnapshot errSnap = mailbox.readStatusFast();
                    if (destroyed || activeOpGen.get() != opGen) return;
                    postUi(() -> {
                        if (activeOpGen.get() != opGen) return;
                        setControlsEnabled(true);
                        applySnapshot(errSnap);
                        scheduleAutoSync();
                        String err = retryRes.body.trim();
                        showToast("后端重试失败 (code=" + retryRes.exitCode + ")" + (err.isEmpty() ? "" : ": " + err));
                    });
                    return;
                }
            }

            MailboxClient.Reply res = mailbox.send(action, arg, 4000L);
            if (destroyed || activeOpGen.get() != opGen) return;

            StatusSnapshot snap = (res.exitCode == 0)
                    ? MailboxClient.parseStatus(res.body)
                    : mailbox.readStatusFast();

            // Poll for live runtime acknowledgment on engine switch (fast 60 ms status_poll, no logcat stall).
            if (res.exitCode == 0 && expectedBackend != null && snap.serviceAlive) {
                if (!expectGenAdvance && isSwitchAcked(snap, expectedBackend, arg, false, preGen, prePid, preStart)) {
                    // Brief settle guard when superseding/cancelling back to the active backend so a
                    // buffered frame from the superseded flip cannot silently invert the runtime.
                    if (!sleepInterruptible(140L, opGen)) {
                        return;
                    }
                    snap = mailbox.readStatusFast();
                    if (destroyed || activeOpGen.get() != opGen) return;
                }
                if (!isSwitchAcked(snap, expectedBackend, arg, expectGenAdvance, preGen, prePid, preStart)) {
                    final boolean waitingStockColdInit = STOCK.equals(expectedBackend)
                            && (!snap.runtimeFresh
                                || (!"1".equals(snap.stockReady) && !"1".equals(snap.stockFailed)));
                    final long pollBudgetMs = waitingStockColdInit ? 12_000L : 3_000L;
                    final long pollIntervalMs = waitingStockColdInit ? 150L : 60L;
                    final long deadlineMs = SystemClock.elapsedRealtime() + pollBudgetMs;

                    if (waitingStockColdInit) {
                        final StatusSnapshot initSnap = snap;
                        allowQuestCancel = true;
                        postUi(() -> {
                            if (activeOpGen.get() != opGen) return;
                            applySnapshot(initSnap);
                            showColdLoading(initSnap);
                            optQuest.setEnabled(true);
                            optQuest.setAlpha(1f);
                            engineBannerText.setText("正在后台加载原厂手追引擎，SLAM 不受影响 · 点击 Quest 卡片可取消并保持 Quest");
                            showToast("正在后台加载原厂手追引擎，SLAM 不受影响...");
                        });
                    }

                    while (SystemClock.elapsedRealtime() < deadlineMs
                            && !isSwitchAcked(snap, expectedBackend, arg, expectGenAdvance, preGen, prePid, preStart)
                            && !destroyed
                            && activeOpGen.get() == opGen) {
                        if (STOCK.equals(expectedBackend) && snap.runtimeFresh && "1".equals(snap.stockFailed)) {
                            break;
                        }
                        if (!sleepInterruptible(pollIntervalMs, opGen)) {
                            return;
                        }
                        snap = mailbox.readStatusFast();
                        if (activeOpGen.get() != opGen) return;
                        if (!snap.serviceAlive) break;
                        if (waitingStockColdInit
                                && !isSwitchAcked(snap, expectedBackend, arg, expectGenAdvance, preGen, prePid, preStart)
                                && !(snap.runtimeFresh && "1".equals(snap.stockFailed))) {
                            final StatusSnapshot progressSnap = snap;
                            postUi(() -> {
                                if (activeOpGen.get() != opGen) return;
                                updatePills(progressSnap);
                                optStock.setReadiness("后台加载中", Ui.AMBER, true);
                            });
                        }
                    }
                }
            }

            // Poll briefly for reset_calib / retry_backend runtime acknowledgment (last_*_applied == arg).
            final boolean isReset = MailboxClient.ACTION_RESET_CALIB.equals(action);
            final boolean isRetry = MailboxClient.ACTION_RETRY_BACKEND.equals(action);
            boolean tokenAcked = true;
            if (res.exitCode == 0 && (isReset || isRetry)) {
                tokenAcked = isTokenAcked(snap, arg, isRetry);
                if (!tokenAcked && snap.serviceAlive) {
                    final long deadlineMs = SystemClock.elapsedRealtime() + 2000L;
                    while (SystemClock.elapsedRealtime() < deadlineMs
                            && !tokenAcked
                            && !destroyed
                            && activeOpGen.get() == opGen) {
                        if (!sleepInterruptible(60L, opGen)) {
                            return;
                        }
                        snap = mailbox.readStatusFast();
                        if (activeOpGen.get() != opGen) return;
                        tokenAcked = isTokenAcked(snap, arg, isRetry);
                    }
                }
            }

            if (destroyed || activeOpGen.get() != opGen) return;

            // Fetch ONE full status snapshot (including latest QuestHandTracking log lines) on settle.
            if (res.exitCode == 0) {
                StatusSnapshot fullSnap = mailbox.readStatus();
                if (destroyed || activeOpGen.get() != opGen) return;
                if (fullSnap.daemonReachable) {
                    snap = fullSnap;
                }
            }

            final StatusSnapshot finalSnap = snap;
            final boolean finalTokenAcked = !(isReset || isRetry) || isTokenAcked(finalSnap, arg, isRetry);
            final boolean acked = expectedBackend != null
                    ? isSwitchAcked(finalSnap, expectedBackend, arg, expectGenAdvance, preGen, prePid, preStart)
                    : finalTokenAcked;
            allowQuestCancel = false;
            postUi(() -> {
                if (activeOpGen.get() != opGen) return;
                setControlsEnabled(true);
                applySnapshot(finalSnap);
                scheduleAutoSync();
                if (isReset || isRetry) {
                    TextView meta = isReset ? resetMeta : retryMeta;
                    String verb = isReset ? "重置" : "重试";
                    if (res.exitCode == 0 && acked) {
                        meta.setText("上次" + verb + "：" + clock.format(new Date()) + "（已生效）");
                    } else if (res.exitCode == 0 && (!finalSnap.serviceAlive || "STOPPED".equals(finalSnap.runtimeState))) {
                        meta.setText("上次" + verb + "：手追未运行（未受理）");
                    } else if (res.exitCode == 0 && isRetry && finalSnap.runtimeFresh && "0".equals(finalSnap.questReady)) {
                        meta.setText("上次重试：Quest 初始加载失败，需重启服务");
                    } else if (res.exitCode == 0) {
                        meta.setText(verb + "未确认（等待手追活动帧）");
                    } else {
                        meta.setText("上次" + verb + "：执行失败");
                    }
                }
                if (res.exitCode != 0) {
                    String err = res.body.trim();
                    showToast("执行失败 (code=" + res.exitCode + ")" + (err.isEmpty() ? "" : ": " + err));
                } else if (!acked) {
                    if (isReset || isRetry) {
                        String verb = isReset ? "重置" : "重试";
                        if (!finalSnap.serviceAlive || "STOPPED".equals(finalSnap.runtimeState)) {
                            showToast("当前手追未运行，" + verb + "未被受理（启动手追后再点一次）");
                        } else if (isRetry && finalSnap.runtimeFresh && "0".equals(finalSnap.questReady)) {
                            showToast("Quest 初始加载失败，请点“重启服务”重新加载模型");
                        } else {
                            showToast("已提交" + verb + "请求，等待运行时确认（手追可能处于空闲）");
                        }
                    } else if (!finalSnap.serviceAlive || "STOPPED".equals(finalSnap.runtimeState)) {
                        showToast("已写入请求 (" + arg + ")，当前手追服务已停止（重启后生效）");
                    } else if (!finalSnap.runtimeFresh) {
                        showToast("已写入请求 (" + arg + ")，运行时状态尚未同步（稍后刷新查看）");
                    } else if (STOCK.equals(expectedBackend) && "1".equals(finalSnap.stockFailed)) {
                        showToast("原厂手追引擎加载失败，已保持 Quest 运行（SLAM 不受影响）");
                    } else if (STOCK.equals(expectedBackend) && "1".equals(finalSnap.stockInitializing)) {
                        showToast("仍在后台加载原厂引擎，完成后会自动切换（无需重启服务）");
                    } else if (QUEST.equals(expectedBackend) && "0".equals(finalSnap.questReady)) {
                        showToast("Quest 初始加载失败，请重启追踪服务以重新加载 Quest");
                    } else {
                        String cur = finalSnap.activeBackend.isEmpty() ? "未回报" : finalSnap.activeBackend;
                        showToast("已写入请求 (" + arg + ")，等待服务确认（当前运行：" + cur + "）");
                    }
                } else {
                    showToast(successToast);
                }
            });
        });
    }

    private static boolean isTokenAcked(StatusSnapshot snap, String token, boolean retry) {
        String applied = retry ? snap.lastRetryApplied : snap.lastResetApplied;
        return snap.daemonReachable
                && snap.serviceAlive
                && snap.runtimeFresh
                && !"STOPPED".equals(snap.runtimeState)
                && token != null
                && token.equals(applied);
    }

    private static boolean isSwitchAcked(StatusSnapshot snap,
                                         String expectedBackend,
                                         String expectedEnableArg,
                                         boolean expectGenAdvance,
                                         long preGen,
                                         String prePid,
                                         String preStart) {
        if (!snap.daemonReachable || !snap.serviceAlive || !snap.runtimeFresh
                || "STOPPED".equals(snap.runtimeState)) {
            return false;
        }
        boolean propOk = "0".equals(expectedEnableArg)
                ? "0".equals(snap.enableVal)
                : !"0".equals(snap.enableVal);
        if (!propOk) {
            return false;
        }
        if (!snap.desiredBackend.isEmpty() && !expectedBackend.equals(snap.desiredBackend)) {
            return false;
        }
        if (!expectedBackend.equals(snap.activeBackend)) {
            return false;
        }
        boolean sameService = !prePid.isEmpty()
                && prePid.equals(snap.servicePid)
                && preStart.equals(snap.serviceStartTime);
        return !expectGenAdvance || !sameService || preGen < 0 || snap.switchGen > preGen;
    }

    private void restartTrackingService() {
        final long opGen = activeOpGen.incrementAndGet();
        allowQuestCancel = false;
        restartingService = true;
        setControlsEnabled(false, false);
        btnRestart.setLabel("重启中…");
        setHeaderStatus("重启中", Ui.AMBER, true, true);
        showToast("正在重启 pvrtrackingservice...");
        executor.execute(() -> {
            if (destroyed || activeOpGen.get() != opGen) return;
            MailboxClient.Reply res = mailbox.send(MailboxClient.ACTION_RESTART_SERVICE, "", 12000L);
            StatusSnapshot snap = (res.exitCode == 0)
                    ? MailboxClient.parseStatus(res.body)
                    : mailbox.readStatus();
            if (res.exitCode == 0) {
                snap.hasLogs = true;
            }
            if (destroyed || activeOpGen.get() != opGen) return;
            postUi(() -> {
                if (activeOpGen.get() != opGen) return;
                restartingService = false;
                btnRestart.setLabel("重启服务…");
                setControlsEnabled(true);
                applySnapshot(snap);
                scheduleAutoSync();
                if (res.exitCode == 0) {
                    showToast("pvrtrackingservice 已重启（新 PID 已上线）");
                    mainHandler.postDelayed(() -> {
                        if (!destroyed && resumed && !busy && !restartingService) {
                            refreshStatus(false);
                        }
                    }, 1500);
                } else {
                    String err = res.body.trim();
                    showToast("重启失败 (code=" + res.exitCode + ")" + (err.isEmpty() ? "" : ": " + err));
                }
            });
        });
    }

    private void refreshStatus(final boolean notifyToast) {
        if (busy || statusPollInFlight) return;
        statusPollInFlight = true;
        final long expectedGen = activeOpGen.get();
        if (logState != null && notifyToast) {
            setLogState("刷新中…", Ui.ACCENT, true);
        }
        executor.execute(() -> {
            if (destroyed || activeOpGen.get() != expectedGen) {
                postUi(() -> { statusPollInFlight = false; });
                return;
            }
            StatusSnapshot snap = mailbox.readStatus();
            if (destroyed || activeOpGen.get() != expectedGen) {
                postUi(() -> { statusPollInFlight = false; });
                return;
            }
            postUi(() -> {
                statusPollInFlight = false;
                if (activeOpGen.get() != expectedGen) return;
                applySnapshot(snap);
                if (notifyToast) {
                    showToast(snap.daemonReachable ? "状态与日志已刷新" : "后台控制服务未响应");
                }
                scheduleAutoSync();
            });
        });
    }

    private void refreshStatusFast() {
        if (busy || restartingService || statusPollInFlight) return;
        statusPollInFlight = true;
        final long expectedGen = activeOpGen.get();
        executor.execute(() -> {
            if (destroyed || activeOpGen.get() != expectedGen) {
                postUi(() -> { statusPollInFlight = false; });
                return;
            }
            StatusSnapshot snap = mailbox.readStatusFast();
            if (destroyed || activeOpGen.get() != expectedGen) {
                postUi(() -> { statusPollInFlight = false; });
                return;
            }
            postUi(() -> {
                statusPollInFlight = false;
                if (activeOpGen.get() != expectedGen || busy || restartingService) return;
                applySnapshot(snap);
                scheduleAutoSync();
            });
        });
    }

    // ------------------------------------------------------------------ render

    private void markEnginePending(boolean wantQuest) {
        EngineOption target = wantQuest ? optQuest : optStock;
        target.setState(false, "切换中…", Ui.ACCENT, "正在等待运行时确认", Ui.ACCENT);
        showBanner(Glyph.PULSE, Ui.ACCENT, wantQuest ? "正在切换至 Quest 2 手追…" : "正在切回 PICO 原厂手追…");
        setHeaderStatus("切换中", Ui.ACCENT, true, true);
    }

    private void showColdLoading(StatusSnapshot s) {
        optQuest.setState(true, "运行中", Ui.SAGE, "原厂引擎就绪前保持 Quest 运行", 0);
        optStock.setState(false, "后台加载中", Ui.AMBER, "首次加载 SNPE 模型约 4~6 秒", Ui.AMBER);
        optStock.setReadiness("后台加载中", Ui.AMBER, true);
        showBanner(Glyph.PULSE, Ui.AMBER, "正在后台加载原厂手追引擎，SLAM 不受影响…");
        setHeaderStatus("切换中", Ui.AMBER, true, true);
        ambient.setAccent(Ui.AMBER);
    }

    private void setHeaderStatus(String text, int tone, boolean pulsing, boolean fast) {
        headerDot.setState(tone, pulsing, fast);
        headerState.setText(text);
        boolean neutral = tone == Ui.NEUTRAL;
        headerState.setTextColor(neutral ? Ui.TEXT_2 : Ui.soft(tone, 0.45f));
        headerPill.setBackground(Ui.rounded(neutral ? Ui.INSET : Ui.alpha(tone, 0x14),
                neutral ? Ui.INSET_STROKE : Ui.alpha(tone, 0x40), dpf(22), Math.max(1, dp(1))));
    }

    private void applySnapshot(StatusSnapshot s) {
        if (!s.hasLogs && s.daemonReachable && last != null && last.daemonReachable
                && !last.logLines.isEmpty()
                && s.serviceAlive == last.serviceAlive
                && s.servicePid.equals(last.servicePid)
                && s.serviceStartTime.equals(last.serviceStartTime)) {
            s.logLines.addAll(last.logLines);
        } else if (s.hasLogs && s.daemonReachable) {
            lastLogRefreshClock = clock.format(new Date());
        } else if (!s.hasLogs && (!s.serviceAlive || last == null
                || !s.servicePid.equals(last.servicePid)
                || !s.serviceStartTime.equals(last.serviceStartTime))) {
            lastLogRefreshClock = "";
        }
        last = s;
        updatePills(s);
        renderLogs(s);
        renderMultimodal(s);

        if (!s.daemonReachable) {
            if (s.connecting) {
                setHeaderStatus("连接中", Ui.ACCENT, true, true);
                optQuest.setState(false, "读取中", Ui.NEUTRAL, "", 0);
                optStock.setState(false, "读取中", Ui.NEUTRAL, "", 0);
                engineBanner.setVisibility(View.GONE);
                detControl.setSelectedIndex(-1);
                detMeta.setText("读取中…");
                detDesc.setText("");
                setLogState("连接中…", Ui.ACCENT, true);
                return;
            }
            setHeaderStatus("未连接", Ui.AMBER, false, false);
            optQuest.setState(false, "未知", Ui.NEUTRAL, "点击重试连接", 0);
            optStock.setState(false, "未知", Ui.NEUTRAL, "点击重试连接", 0);
            showBanner(Glyph.WARN, Ui.AMBER, "后台守护进程未响应：请确认 PicoHandEnhance Magisk 模块已刷入并生效，点击任一引擎卡片可重试。");
            detControl.setSelectedIndex(-1);
            detMeta.setText("未知");
            detDesc.setText("连接守护进程后显示当前检测频率。");
            ambient.setAccent(Ui.AMBER);
            setLogState("未连接", Ui.AMBER, false);
            return;
        }

        boolean fresh = s.serviceAlive && s.runtimeFresh;
        boolean requestedQuest = !"0".equals(s.enableVal);
        boolean activeQuest = (fresh && !s.activeBackend.isEmpty())
                ? QUEST.equals(s.activeBackend)
                : requestedQuest;
        boolean stockLoading = fresh && "1".equals(s.stockInitializing);
        boolean mismatch = fresh && !s.activeBackend.isEmpty() && (activeQuest != requestedQuest);
        boolean stopped = !s.serviceAlive || (fresh && "STOPPED".equals(s.runtimeState));
        boolean stale = s.serviceAlive && !s.runtimeFresh;
        boolean unreported = fresh && s.activeBackend.isEmpty();
        boolean degraded = fresh && "1".equals(s.questDegraded);
        boolean stockFailed = fresh && "1".equals(s.stockFailed);

        // Header status
        int accent = Ui.ACCENT;
        if (stopped) {
            setHeaderStatus(s.serviceAlive ? "手追未开启" : "服务离线", Ui.NEUTRAL, false, false);
            accent = Ui.AMBER;
        } else if (stale) {
            setHeaderStatus("待同步", Ui.AMBER, true, false);
            accent = Ui.AMBER;
        } else if (stockLoading) {
            setHeaderStatus("切换中", Ui.AMBER, true, true);
            accent = Ui.AMBER;
        } else if (mismatch || unreported) {
            setHeaderStatus(unreported ? "未回报" : "切换中", Ui.AMBER, true, false);
            accent = Ui.AMBER;
        } else {
            setHeaderStatus(activeQuest ? "Quest 2 HTA" : "PICO 原厂", Ui.SAGE, true, false);
        }
        ambient.setAccent(accent);

        // Engine cards
        String activeHint = stopped
                ? (s.serviceAlive ? "手追关闭，开启手追后生效" : "服务未运行，启动后生效")
                : stale ? "等待手追会话启动" : "当前引擎";
        if (activeQuest) {
            if (stockLoading) {
                showColdLoading(s);
                engineBannerText.setText("正在后台加载原厂手追引擎，SLAM 不受影响 · 点击 Quest 卡片可取消并保持 Quest");
            } else {
                optQuest.setState(true,
                        stopped ? "已停止" : stale ? "待激活" : degraded ? "已降级" : unreported ? "已请求 · 未回报" : "运行中",
                        stopped || stale || degraded || unreported ? Ui.AMBER : Ui.SAGE, activeHint, 0);
                optStock.setState(false,
                        stockFailed ? "加载失败" : mismatch ? "已请求" : "待命",
                        stockFailed ? Ui.DANGER : mismatch ? Ui.AMBER : Ui.NEUTRAL,
                        stockFailed ? "原厂库加载失败，点击重试（无需重启）" : "点击切换到原厂引擎", 0);
            }
        } else {
            optStock.setState(true,
                    stopped ? "已停止" : stale ? "待激活" : unreported ? "已请求 · 未回报" : "运行中",
                    stopped || stale || unreported ? Ui.AMBER : Ui.SAGE, activeHint, 0);
            optQuest.setState(false,
                    degraded ? "已降级" : mismatch ? "已请求" : "待命",
                    degraded || mismatch ? Ui.AMBER : Ui.NEUTRAL,
                    degraded ? "Quest 故障已降级，点击重试恢复" : "点击切换到 Quest 2 手追", 0);
        }

        if (!stockLoading) {
            if (!s.serviceAlive) {
                showBanner(Glyph.WARN, Ui.AMBER, "pvrtrackingservice 当前未运行，切换配置会在服务启动后生效。");
            } else if (stopped) {
                showBanner(Glyph.WARN, Ui.AMBER, "手追功能当前未开启，切换配置会在开启手追后生效。");
            } else if (stale) {
                showBanner(Glyph.WARN, Ui.AMBER, "pvrtrackingservice 已启动但尚未回报本次进程的手追状态（可能处于手柄模式或刚重启）。");
            } else if (degraded) {
                showBanner(Glyph.WARN, Ui.AMBER, "Quest 引擎已故障降级至原厂，点击 Quest 卡片可直接重试恢复。");
            } else if (stockFailed && activeQuest) {
                showBanner(Glyph.WARN, Ui.DANGER, "原厂手追引擎加载失败，已保持 Quest 运行，点击原厂卡片可重试加载。");
            } else if (mismatch) {
                showBanner(Glyph.PULSE, Ui.AMBER, "请求的引擎与当前运行引擎不一致，等待服务确认…");
            } else if (!s.origLibExists) {
                showBanner(Glyph.WARN, Ui.AMBER, "未检测到 libHandTracking_orig.so，双引擎模块可能未生效。");
            } else {
                engineBanner.setVisibility(View.GONE);
            }
        }

        // Detection interval
        String want = s.detIntervalVal.isEmpty() ? "3" : s.detIntervalVal;
        int detIndex = -1;
        for (int i = 1; i <= 6; i++) {
            if (String.valueOf(i).equals(want)) {
                detIndex = i - 1;
            }
        }
        detControl.setSelectedIndex(detIndex);
        if ("1".equals(want)) {
            detDesc.setText("配置为逐帧重检，丢手后重新捕获最快，功耗与发热最高。");
        } else if ("2".equals(want)) {
            detDesc.setText("配置为每 2 帧周期重检，重新捕获比默认档更快，功耗略高。");
        } else if ("3".equals(want)) {
            detDesc.setText("配置为每 3 帧周期重检，流畅与功耗更均衡（默认；30 Hz 手柄模式自动上限 2）。");
        } else if (detIndex >= 0) {
            detDesc.setText("配置为每 " + want + " 帧周期重检，功耗更低（30 Hz 手柄模式自动上限 2）。");
        } else {
            detDesc.setText("当前为自定义重检间隔 " + s.detIntervalVal + "，选择任一档位即可恢复预设。");
        }
        String propTag = "配置=" + (s.detIntervalVal.isEmpty() ? "默认(3)" : s.detIntervalVal);
        boolean detPending = fresh && !s.rtDetInterval.isEmpty() && !want.equals(s.rtDetInterval);
        if (fresh && !s.rtDetInterval.isEmpty()) {
            propTag += " · 运行时配置=" + s.rtDetInterval + (detPending ? "（待生效）" : "");
        }
        if (fresh && "1".equals(s.controllerMode)) {
            propTag += " · 30Hz≤2";
        }
        detMeta.setText(propTag);
        detMeta.setTextColor(detPending ? Ui.AMBER : Ui.TEXT_3);

        if (lastLogRefreshClock.isEmpty()) {
            setLogState("状态已同步", Ui.SAGE, false);
        } else {
            setLogState("日志 " + lastLogRefreshClock, Ui.SAGE, false);
        }
    }

    private void renderMultimodal(StatusSnapshot s) {
        if (!s.daemonReachable) {
            mmBadge.set(s.connecting ? "读取中" : "状态未知", Ui.NEUTRAL, false);
            mmMeta.setText(s.connecting ? "读取中…" : "连接守护进程后显示");
            mmEnableRow.setChecked(false, false);
            mmSuppressRow.setChecked(false, false);
            mmCmControl.setSelectedIndex(-1);
            mmCmMeta.setText("");
            return;
        }
        if (s.mmLayerInstalled) {
            mmBadge.set("扩展层已就绪", Ui.SAGE, false);
        } else {
            mmBadge.set("未挂载（需装模块并重启）", Ui.AMBER, false);
        }
        boolean mmOn = !"0".equals(s.mmEnableVal);
        boolean suppressOn = !"0".equals(s.mmSuppressVal);
        String cm = s.mmSuppressCmVal.isEmpty() ? "13" : s.mmSuppressCmVal;
        mmEnableRow.setChecked(mmOn, true);
        mmSuppressRow.setChecked(suppressOn, true);
        int cmIndex = -1;
        for (int i = 0; i < CM_VALUES.length; i++) {
            if (CM_VALUES[i].equals(cm)) {
                cmIndex = i;
            }
        }
        mmCmControl.setSelectedIndex(cmIndex);
        mmCmMeta.setText(cmIndex >= 0 ? "" : "自定义 " + cm + " cm");
        mmMeta.setText("forwardloader · mm=" + (mmOn ? "1" : "0")
                + " · suppress=" + (suppressOn ? "1" : "0") + " · " + cm + "cm");
    }

    private void updatePills(StatusSnapshot s) {
        if (!s.daemonReachable) {
            chipPid.set("PID —", Ui.NEUTRAL, false);
            chipRuntime.set(s.connecting ? "守护进程 · 连接中" : "守护进程 · 未连接",
                    s.connecting ? Ui.ACCENT : Ui.AMBER, s.connecting);
            chipInput.set("输入 · 未知", Ui.NEUTRAL, false);
            chipCtrl.setVisibility(View.GONE);
            chipLib.set("双引擎库 · 未知", Ui.NEUTRAL, false);
            optQuest.setReadiness("引擎状态未知", Ui.NEUTRAL, false);
            optStock.setReadiness("引擎状态未知", Ui.NEUTRAL, false);
            return;
        }

        boolean fresh = s.serviceAlive && s.runtimeFresh;
        String shownPid = s.serviceAlive ? (!s.servicePid.isEmpty() ? s.servicePid : s.pid) : "—";
        if (shownPid.isEmpty()) shownPid = "—";
        chipPid.set("PID " + shownPid + " · 热切 #"
                        + ((fresh && s.switchGen >= 0) ? String.valueOf(s.switchGen) : "—"),
                s.serviceAlive ? Ui.SAGE : Ui.NEUTRAL, false);

        if (!s.serviceAlive) {
            chipRuntime.set("追踪服务 · 离线", Ui.NEUTRAL, false);
        } else if (!s.runtimeFresh) {
            chipRuntime.set("运行时 · 待同步", Ui.AMBER, true);
        } else if ("STOPPED".equals(s.runtimeState)) {
            chipRuntime.set("运行时 · STOPPED", Ui.NEUTRAL, false);
        } else {
            chipRuntime.set("运行时 · " + (s.runtimeState.isEmpty() ? "已同步" : s.runtimeState), Ui.SAGE, false);
        }

        if ("0".equals(s.activeInputDevice)) {
            chipInput.set("输入 · 手柄", Ui.SAGE, false);
        } else if ("1".equals(s.activeInputDevice)) {
            chipInput.set("输入 · 裸手", Ui.ACCENT, false);
        } else {
            chipInput.set("输入 · 未回报", Ui.NEUTRAL, false);
        }

        if (fresh && "1".equals(s.controllerMode)) {
            chipCtrl.setVisibility(View.VISIBLE);
            chipCtrl.set("手柄模式 · 被动 30 Hz", Ui.AMBER, false);
        } else {
            chipCtrl.setVisibility(View.GONE);
        }

        if (s.origLibExists) {
            chipLib.set("双引擎库 · 已安装", Ui.SAGE, false);
        } else {
            chipLib.set("双引擎库 · 缺少 orig.so", Ui.AMBER, false);
        }

        if (!s.serviceAlive) {
            optQuest.setReadiness("服务离线", Ui.NEUTRAL, false);
            optStock.setReadiness("服务离线", Ui.NEUTRAL, false);
            return;
        }
        if (!fresh) {
            optQuest.setReadiness("待同步", Ui.NEUTRAL, false);
            optStock.setReadiness("待同步", Ui.NEUTRAL, false);
            return;
        }
        if ("1".equals(s.questDegraded)) {
            optQuest.setReadiness("已降级", Ui.AMBER, false);
        } else if ("1".equals(s.questReady)) {
            optQuest.setReadiness("引擎就绪", Ui.SAGE, false);
        } else if (s.questReady.isEmpty()) {
            optQuest.setReadiness("未回报", Ui.NEUTRAL, false);
        } else {
            optQuest.setReadiness("未就绪", Ui.NEUTRAL, false);
        }

        if ("1".equals(s.stockInitializing)) {
            optStock.setReadiness("后台加载中", Ui.AMBER, true);
        } else if ("1".equals(s.stockFailed)) {
            optStock.setReadiness("加载失败", Ui.DANGER, false);
        } else if ("1".equals(s.stockReady)) {
            optStock.setReadiness("引擎就绪", Ui.SAGE, false);
        } else if (s.stockReady.isEmpty()) {
            optStock.setReadiness("未回报", Ui.NEUTRAL, false);
        } else {
            optStock.setReadiness("未加载 · 首次切换时加载", Ui.NEUTRAL, false);
        }
    }

    private void showBanner(int glyph, int tone, String text) {
        engineBanner.setVisibility(View.VISIBLE);
        engineBanner.setBackground(Ui.rounded(Ui.alpha(tone, 0x12), Ui.alpha(tone, 0x38), dpf(14), Math.max(1, dp(1))));
        ImageView iv = (ImageView) engineBanner.getChildAt(0);
        iv.setImageDrawable(new Glyph(glyph, dp(20), Ui.soft(tone, 0.15f)));
        engineBannerText.setText(text);
        engineBannerText.setTextColor(Ui.soft(tone, 0.65f));
    }

    private void renderLogs(StatusSnapshot s) {
        logList.removeAllViews();
        if (!s.daemonReachable) {
            addLogRow("", 'W', s.message);
            return;
        }
        if (s.logLines.isEmpty()) {
            TextView empty = Ui.text(this, "暂无 QuestHandTracking 日志", 14, Ui.TEXT_3, Ui.MONO);
            empty.setGravity(Gravity.CENTER);
            logList.addView(empty, new LinearLayout.LayoutParams(-1, dp(108)));
            return;
        }
        for (String raw : s.logLines) {
            LogEntry e = LogEntry.parse(raw);
            addLogRow(e.time, e.level, e.styledMessage());
        }
    }

    private void addLogRow(String time, char level, CharSequence message) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, dp(7), 0, dp(7));

        TextView tvTime = Ui.text(this, time.length() > 8 ? time.substring(0, 8) : time,
                13, Ui.TEXT_3, Ui.MONO);
        tvTime.setMinWidth(dp(76));
        row.addView(tvTime);

        int lc = LogEntry.levelColor(level);
        TextView tvLevel = Ui.text(this, String.valueOf(level), 11.5f, Ui.soft(lc, 0.2f), Ui.MONO);
        tvLevel.setGravity(Gravity.CENTER);
        tvLevel.setBackground(Ui.rounded(Ui.alpha(lc, 0x1C), Ui.alpha(lc, 0x48), dpf(5), Math.max(1, dp(1))));
        LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(dp(22), dp(20));
        llp.topMargin = dp(1);
        llp.rightMargin = dp(12);
        row.addView(tvLevel, llp);

        TextView tvMsg = Ui.text(this, message, 13.5f, Ui.LOG_TEXT, Ui.MONO);
        tvMsg.setLineSpacing(dpf(3), 1f);
        tvMsg.setTextIsSelectable(false);
        row.addView(tvMsg, new LinearLayout.LayoutParams(0, -2, 1f));

        if (logList.getChildCount() > 0) {
            logList.addView(Ui.divider(this), new LinearLayout.LayoutParams(-1, 1));
        }
        logList.addView(row, matchWrap(0));
    }

    private void setLogState(String text, int color, boolean pulsing) {
        logState.setText(text);
        logState.setTextColor(color == Ui.SAGE ? Ui.TEXT_3 : Ui.soft(color, 0.2f));
        logDot.setState(color, pulsing, true);
    }

    private void setControlsEnabled(boolean enabled) {
        setControlsEnabled(enabled, false);
    }

    private void setControlsEnabled(boolean enabled, boolean keepEnginesInteractive) {
        busy = !enabled;
        boolean enginesEnabled = enabled || keepEnginesInteractive;
        optQuest.setEnabled(enginesEnabled);
        optStock.setEnabled(enginesEnabled);
        detControl.setEnabled(enabled);
        mmEnableRow.setEnabled(enabled);
        mmSuppressRow.setEnabled(enabled);
        mmCmControl.setEnabled(enabled);
        btnReset.setEnabled(enabled);
        btnRetry.setEnabled(enabled);
        btnRefresh.setEnabled(enabled);
        btnRestart.setEnabled(enabled);
        float a = enginesEnabled ? 1f : 0.85f;
        optQuest.setAlpha(a);
        optStock.setAlpha(a);
        if (busy) {
            setLogState("执行中…", Ui.ACCENT, true);
        }
    }

    // ------------------------------------------------------------------ utils

    private void postUi(Runnable r) {
        if (!destroyed) {
            mainHandler.post(() -> {
                if (!destroyed && !isFinishing()) {
                    r.run();
                }
            });
        }
    }

    private void showToast(String msg) {
        Toast.makeText(this, msg, Toast.LENGTH_SHORT).show();
    }

    private LinearLayout.LayoutParams matchWrap(int topMarginDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = dp(topMarginDp);
        return lp;
    }

    private LinearLayout.LayoutParams hairline(int topMarginDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, Math.max(1, dp(1)));
        lp.topMargin = dp(topMarginDp);
        return lp;
    }

    /** Full-width row whose inner padding aligns its text with the card content edge. */
    private LinearLayout.LayoutParams bleed(int topMarginDp) {
        LinearLayout.LayoutParams lp = matchWrap(topMarginDp);
        lp.leftMargin = -dp(14);
        lp.rightMargin = -dp(14);
        return lp;
    }

    private int dp(float v) {
        return Ui.dp(this, v);
    }

    private float dpf(float v) {
        return Ui.dpf(this, v);
    }
}
