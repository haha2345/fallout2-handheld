package com.alexbatalov.fallout2ce;

import static org.junit.Assert.assertEquals;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public class AppLanguageTest {
    @Rule
    public TemporaryFolder temporary = new TemporaryFolder();

    @Test
    public void gameLanguagesChooseAppLocales() {
        assertEquals("en", AppLanguage.tagForGameLanguage("english"));
        assertEquals("zh-CN", AppLanguage.tagForGameLanguage("chinese"));
        assertEquals("zh-CN", AppLanguage.tagForGameLanguage("chs"));
        assertEquals("zh-CN", AppLanguage.tagForGameLanguage("zh-Hans"));
        assertEquals("zh-TW", AppLanguage.tagForGameLanguage("cht"));
        assertEquals("zh-TW", AppLanguage.tagForGameLanguage("traditional-chinese"));
        assertEquals("zh-TW", AppLanguage.tagForGameLanguage("zh-Hant"));
    }

    @Test
    public void uiFontMatchesTheChineseScript() {
        assertEquals("ce.dat/fonts/cjk/MiSans-Medium.ttf", AppLanguage.uiFontAssetForLanguageTag("zh-CN"));
        assertEquals("ce.dat/fonts/cjk/MiSans-Medium.ttf", AppLanguage.uiFontAssetForLanguageTag("zh-TW"));
        assertEquals("ce.dat/fonts/cjk/MiSans-Medium.ttf", AppLanguage.uiFontAssetForLanguageTag("zh-HK"));
        assertEquals("ce.dat/fonts/cjk/MiSansLatin-Medium.ttf", AppLanguage.uiFontAssetForLanguageTag("en"));
        assertEquals("ce.dat/fonts/cjk/MiSansLatin-Medium.ttf", AppLanguage.uiFontAssetForLanguageTag(""));
    }

    @Test
    public void safeConfigPathNormalizesBackslashesAndRejectsTraversal() {
        assertEquals("sub/custom.cfg", GameLanguage.safeConfigPath("sub\\custom.cfg"));
        assertEquals("my..game.cfg", GameLanguage.safeConfigPath("my..game.cfg"));
        for (String bad : new String[] {
            null, "", "   ", "..", "../fallout2.cfg", "..\\fallout2.cfg",
            "sub/..", "sub\\..", "a/../b.cfg", "a\\..\\b.cfg",
            "/etc/passwd", "\\etc\\passwd", "C:\\fallout2.cfg", "sub/", "a\0b.cfg"
        }) {
            assertEquals("expected fallback for: " + bad, "fallout2.cfg", GameLanguage.safeConfigPath(bad));
        }
    }

    @Test
    public void gameLanguageReadsOversizedConfigWithinOneMegabyteCap() throws Exception {
        File game = temporary.newFolder("oversized-cfg");
        File cfg = new File(game, "fallout2.cfg");
        try (FileOutputStream out = new FileOutputStream(cfg)) {
            out.write("[system]\nlanguage=chs\n".getBytes(StandardCharsets.ISO_8859_1));
            byte[] pad = new byte[65536];
            Arrays.fill(pad, (byte) ';');
            for (int index = 0; index < 24; index++) {
                out.write(pad);
                out.write('\n');
            }
        }
        assertEquals("chs", GameLanguage.detect(game));
    }
}
