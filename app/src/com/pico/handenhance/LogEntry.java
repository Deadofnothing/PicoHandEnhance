package com.pico.handenhance;

import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** One logcat line split into time / level / message for the diagnostics console. */
final class LogEntry {

    private static final Pattern THREADTIME = Pattern.compile(
            "^\\d{2}-\\d{2}\\s+(\\d{2}:\\d{2}:\\d{2}(?:\\.\\d+)?)\\s+\\d+\\s+\\d+\\s+([VDIWEFA])\\s+[^:]*?:\\s?(.*)$");
    private static final Pattern BRIEF = Pattern.compile(
            "^([VDIWEFA])/[^(:]*(?:\\(\\s*\\d+\\))?:\\s?(.*)$");
    private static final Pattern KV = Pattern.compile("([A-Za-z_][\\w.\\-]*)=([^\\s,;]+)");

    final String time;
    final char level;
    final String message;

    private LogEntry(String time, char level, String message) {
        this.time = time;
        this.level = level;
        this.message = message;
    }

    static LogEntry parse(String raw) {
        String line = raw.trim();
        Matcher m = THREADTIME.matcher(line);
        if (m.matches()) {
            return new LogEntry(m.group(1), m.group(2).charAt(0), m.group(3).trim());
        }
        m = BRIEF.matcher(line);
        if (m.matches()) {
            return new LogEntry("", m.group(1).charAt(0), m.group(2).trim());
        }
        return new LogEntry("", 'I', line);
    }

    static int levelColor(char level) {
        switch (level) {
            case 'E':
            case 'F':
            case 'A':
                return Ui.DANGER;
            case 'W':
                return Ui.AMBER;
            case 'I':
                return Ui.SAGE;
            default:
                return Ui.NEUTRAL;
        }
    }

    CharSequence styledMessage() {
        SpannableStringBuilder sb = new SpannableStringBuilder(message);
        Matcher m = KV.matcher(message);
        while (m.find()) {
            sb.setSpan(new ForegroundColorSpan(Ui.TEXT_3), m.start(1), m.end(1) + 1,
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            sb.setSpan(new ForegroundColorSpan(Ui.LOG_VALUE), m.start(2), m.end(2),
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        return sb;
    }
}
