package com.alexbatalov.fallout2ce;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;

public class CrashLogAndProviderTest {
    @Rule
    public TemporaryFolder folder = new TemporaryFolder();

    @Test
    public void readTailBytesCapsLengthAndDoesNotSplitUtf8Characters() throws Exception {
        File logFile = folder.newFile("session_latest.log");
        // 3-byte Chinese characters ("废土日志" = 12 bytes) repeated -> 120 bytes total.
        String unit = "废土日志";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < 10; i++) {
            sb.append(unit);
        }
        byte[] raw = sb.toString().getBytes(StandardCharsets.UTF_8);
        assertEquals(120, raw.length);
        try (FileOutputStream out = new FileOutputStream(logFile)) {
            out.write(raw);
        }

        // Request 10 bytes: lands inside a 3-byte UTF-8 character; leading
        // continuation bytes (0x80..0xBF) must be skipped so decoded UTF-8 has
        // no replacement character U+FFFD and never exceeds maxBytes.
        byte[] tail10 = CrashLog.readTailBytes(logFile, 10);
        assertTrue(tail10.length > 0 && tail10.length <= 10);
        String decoded10 = new String(tail10, StandardCharsets.UTF_8);
        assertFalse("truncated UTF-8 must not produce U+FFFD", decoded10.contains("\uFFFD"));
        assertEquals("土日志", decoded10);

        // Request 11 bytes: also lands on continuation byte of '废', must yield "土日志".
        byte[] tail11 = CrashLog.readTailBytes(logFile, 11);
        assertTrue(tail11.length <= 11);
        assertEquals("土日志", new String(tail11, StandardCharsets.UTF_8));

        // Request 12 bytes: exact character boundary, yields "废土日志".
        byte[] tail12 = CrashLog.readTailBytes(logFile, 12);
        assertEquals(12, tail12.length);
        assertEquals("废土日志", new String(tail12, StandardCharsets.UTF_8));

        // Request larger than file returns entire file untouched.
        byte[] full = CrashLog.readTailBytes(logFile, 512);
        assertArrayEquals(raw, full);

        // Zero / negative maxBytes returns empty array safely.
        assertEquals(0, CrashLog.readTailBytes(logFile, 0).length);
        assertEquals(0, CrashLog.readTailBytes(logFile, -5).length);
    }

    @Test
    public void writeUtf8FileAtomicallyReplacesExistingContentWithoutTempLeftovers() throws Exception {
        File dir = folder.newFolder("logs-write");
        File target = new File(dir, "diagnostic_latest.log");
        CrashLog.writeUtf8File(target, "first version\n");
        assertEquals("first version\n", new String(CrashLog.readTailBytes(target, 1024), StandardCharsets.UTF_8));

        CrashLog.writeUtf8File(target, "second 废土 version\n");
        assertEquals("second 废土 version\n", new String(CrashLog.readTailBytes(target, 1024), StandardCharsets.UTF_8));

        File[] files = dir.listFiles();
        assertNotNull(files);
        assertEquals("only target file should remain (no .tmp/.bak leftovers)", 1, files.length);
        assertEquals("diagnostic_latest.log", files[0].getName());
    }

    @Test
    public void logFileProviderAcceptsOnlySingleSegmentDiagnosticLogs() throws Exception {
        File logsDir = folder.newFolder("private-logs");
        File okDated = new File(logsDir, "diagnostic_20261208-224500.log");
        File okLatest = new File(logsDir, "diagnostic_latest.log");
        File otherLog = new File(logsDir, "crash_latest.log");
        File pending = new File(logsDir, "java_crash_pending.txt");
        assertTrue(okDated.createNewFile());
        assertTrue(okLatest.createNewFile());
        assertTrue(otherLog.createNewFile());
        assertTrue(pending.createNewFile());

        assertEquals(okDated.getCanonicalFile(),
            LogFileProvider.resolveInDir(logsDir, Collections.singletonList("diagnostic_20261208-224500.log")));
        assertEquals(okLatest.getCanonicalFile(),
            LogFileProvider.resolveInDir(logsDir, Collections.singletonList("diagnostic_latest.log")));

        // Reject non-diagnostic files, multi-segment paths, empty, traversal, and control chars.
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.singletonList("crash_latest.log")));
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.singletonList("session_latest.log")));
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.singletonList("java_crash_pending.txt")));
        assertNull(LogFileProvider.resolveInDir(logsDir, Arrays.asList("sub", "diagnostic_latest.log")));
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.emptyList()));
        assertNull(LogFileProvider.resolveInDir(logsDir, null));
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.singletonList("../diagnostic_latest.log")));
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.singletonList("diagnostic_..log")));
        assertNull(LogFileProvider.resolveInDir(logsDir, Collections.singletonList("diagnostic_a\n.log")));
        assertNull(LogFileProvider.resolveInDir(null, Collections.singletonList("diagnostic_latest.log")));
    }

    @Test
    public void installBundledDirStagesAtomicallyAndPreservesExistingDataOnFailure() throws Exception {
        File root = folder.newFolder("bundled-upgrade");

        // Initial install creates ce.dat with marker.
        assertTrue(MainActivity.installBundledDir(root, "1.1.0 100", dest -> {
            assertTrue(dest.mkdirs());
            try (FileOutputStream out = new FileOutputStream(new File(dest, "ce.msg"))) {
                out.write("v1-data".getBytes(StandardCharsets.UTF_8));
            }
        }));
        File ceDat = new File(root, "ce.dat");
        assertTrue(new File(ceDat, ".bundled").isFile());
        assertEquals("v1-data", new String(CrashLog.readTailBytes(new File(ceDat, "ce.msg"), 64), StandardCharsets.UTF_8));
        assertFalse(new File(root, "ce.dat.tmp").exists());
        assertFalse(new File(root, "ce.dat.old").exists());

        // Failed upgrade must leave existing ce.dat intact and clean up ce.dat.tmp.
        assertFalse(MainActivity.installBundledDir(root, "1.1.1 200", dest -> {
            assertTrue(dest.mkdirs());
            try (FileOutputStream out = new FileOutputStream(new File(dest, "partial.tmp"))) {
                out.write("partial".getBytes(StandardCharsets.UTF_8));
            }
            throw new IOException("simulated ENOSPC");
        }));
        assertEquals("v1-data", new String(CrashLog.readTailBytes(new File(ceDat, "ce.msg"), 64), StandardCharsets.UTF_8));
        assertFalse(new File(root, "ce.dat.tmp").exists());

        // Subsequent successful upgrade replaces ce.dat cleanly.
        assertTrue(MainActivity.installBundledDir(root, "1.1.1 200", dest -> {
            assertTrue(dest.mkdirs());
            try (FileOutputStream out = new FileOutputStream(new File(dest, "ce.msg"))) {
                out.write("v2-data".getBytes(StandardCharsets.UTF_8));
            }
        }));
        assertEquals("v2-data", new String(CrashLog.readTailBytes(new File(ceDat, "ce.msg"), 64), StandardCharsets.UTF_8));
        assertFalse(new File(root, "ce.dat.tmp").exists());
        assertFalse(new File(root, "ce.dat.old").exists());

        // Missing sentinel asset must trigger automatic reinstall even if .bundled matches.
        String[] required = new String[] { "fonts/MiSans.ttf" };
        assertTrue(MainActivity.installBundledDir(root, "1.1.1 200", required, dest -> {
            File fonts = new File(dest, "fonts");
            assertTrue(fonts.mkdirs());
            try (FileOutputStream out = new FileOutputStream(new File(fonts, "MiSans.ttf"))) {
                out.write("ttf-ok".getBytes(StandardCharsets.UTF_8));
            }
        }));
        File fontFile = new File(ceDat, "fonts/MiSans.ttf");
        assertTrue(fontFile.isFile());
        assertTrue(fontFile.delete());
        final int[] reinstallCalls = { 0 };
        assertTrue(MainActivity.installBundledDir(root, "1.1.1 200", required, dest -> {
            reinstallCalls[0]++;
            File fonts = new File(dest, "fonts");
            assertTrue(fonts.mkdirs());
            try (FileOutputStream out = new FileOutputStream(new File(fonts, "MiSans.ttf"))) {
                out.write("ttf-healed".getBytes(StandardCharsets.UTF_8));
            }
        }));
        assertEquals(1, reinstallCalls[0]);
        assertEquals("ttf-healed", new String(CrashLog.readTailBytes(fontFile, 64), StandardCharsets.UTF_8));

        // Interrupted swap recovery: ce.dat missing while ce.dat.old exists must restore
        // backup first so a subsequent failed copy never destroys working data.
        File backup = new File(root, "ce.dat.old");
        assertTrue(ceDat.renameTo(backup));
        assertFalse(ceDat.exists());
        assertFalse(MainActivity.installBundledDir(root, "1.1.2 300", required, dest -> {
            throw new IOException("simulated failure during recovery");
        }));
        assertTrue(ceDat.isDirectory());
        assertEquals("ttf-healed", new String(CrashLog.readTailBytes(fontFile, 64), StandardCharsets.UTF_8));
    }

    @Test
    public void mainActivityReadTextCapsAtOneMegabyteAndSafeInsetsReturnsFreshCopy() throws Exception {
        File oversized = folder.newFile("huge.txt");
        byte[] block = new byte[65536];
        Arrays.fill(block, (byte) 'x');
        try (FileOutputStream out = new FileOutputStream(oversized)) {
            for (int index = 0; index < 20; index++) {
                out.write(block);
            }
        }
        String text = MainActivity.readText(oversized);
        assertEquals(1024 * 1024, text.length());

        int[] insets = MainActivity.getSafeInsets();
        assertArrayEquals(new int[] { 0, 0, 0, 0 }, insets);
        insets[0] = 99;
        assertArrayEquals(new int[] { 0, 0, 0, 0 }, MainActivity.getSafeInsets());
    }
}
