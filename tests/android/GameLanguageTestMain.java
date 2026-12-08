package com.alexbatalov.fallout2ce;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Comparator;

public final class GameLanguageTestMain {
    private GameLanguageTestMain() {
    }

    public static void main(String[] args) throws Exception {
        Path root = Files.createTempDirectory("fallout-game-language-");
        try {
            checkConfiguredLanguage(root, "简体语言包");
            checkConfiguredLanguage(root, "繁體語言包");
            checkTextDirectoryAlias(root);
            checkTextDirectoryWithoutConfig(root);
            checkWrongChineseAlias(root);
            checkEnglishDoesNotFollowLooseChineseText(root);
            checkConfiguredFileName(root);
            checkNoGameData(root);
            System.out.println("GameLanguageTestMain: ok");
        } finally {
            deleteTree(root);
        }
    }

    private static void checkConfiguredLanguage(Path root, String name) throws IOException {
        Path game = Files.createDirectories(root.resolve(name));
        Files.write(game.resolve("fallout2.cfg"),
            ("[system]\r\nlanguage=" + (name.startsWith("简") ? "chs" : "cht") + "\r\n")
                .getBytes(StandardCharsets.ISO_8859_1));
        assertEquals(name.startsWith("简") ? "chs" : "cht", GameLanguage.detect(game.toFile()));
    }

    private static void checkTextDirectoryAlias(Path root) throws IOException {
        Path game = Files.createDirectories(root.resolve("别名"));
        Files.write(game.resolve("fallout2.cfg"),
            "[system]\r\nlanguage=chinese\r\n".getBytes(StandardCharsets.ISO_8859_1));
        Files.createDirectories(game.resolve("data/Text/CHS/game"));
        Files.write(game.resolve("data/Text/CHS/game/MISC.MSG"), new byte[0]);
        assertEquals("chs", GameLanguage.detect(game.toFile()));
    }

    private static void checkTextDirectoryWithoutConfig(Path root) throws IOException {
        Path game = Files.createDirectories(root.resolve("只有文本目录"));
        Files.createDirectories(game.resolve("text/CHS/game"));
        Files.write(game.resolve("text/CHS/game/MISC.MSG"), new byte[0]);
        assertEquals("chs", GameLanguage.detect(game.toFile()));
    }

    private static void checkWrongChineseAlias(Path root) throws IOException {
        Path game = Files.createDirectories(root.resolve("错误语言别名"));
        Files.write(game.resolve("fallout2.cfg"),
            "[system]\r\nlanguage=cht\r\n".getBytes(StandardCharsets.ISO_8859_1));
        Files.createDirectories(game.resolve("data/Text/CHS/game"));
        Files.write(game.resolve("data/Text/CHS/game/MISC.MSG"), new byte[0]);
        assertEquals("chs", GameLanguage.detect(game.toFile()));
    }

    private static void checkEnglishDoesNotFollowLooseChineseText(Path root) throws IOException {
        Path game = Files.createDirectories(root.resolve("英文游戏带散装中文"));
        Files.write(game.resolve("fallout2.cfg"),
            "[system]\r\nlanguage=english\r\n".getBytes(StandardCharsets.ISO_8859_1));
        Files.createDirectories(game.resolve("data/Text/CHS/game"));
        Files.write(game.resolve("data/Text/CHS/game/MISC.MSG"), new byte[0]);
        assertEquals("english", GameLanguage.detect(game.toFile()));
    }

    private static void checkConfiguredFileName(Path root) throws IOException {
        Path game = Files.createDirectories(root.resolve("自定义配置文件"));
        Files.write(game.resolve("ddraw.ini"),
            "[Misc]\r\nConfigFile=my-game.cfg\r\n".getBytes(StandardCharsets.ISO_8859_1));
        Files.write(game.resolve("my-game.cfg"),
            "[system]\r\nlanguage=zh-Hant\r\n".getBytes(StandardCharsets.ISO_8859_1));
        assertEquals("cht", GameLanguage.detect(game.toFile()));
    }

    private static void checkNoGameData(Path root) throws IOException {
        Path game = Files.createDirectories(root.resolve("空游戏"));
        if (GameLanguage.detect(game.toFile()) != null) {
            throw new AssertionError("an empty game must keep the device locale");
        }
    }

    private static void assertEquals(String expected, String actual) {
        if (!expected.equals(actual)) {
            throw new AssertionError("expected " + expected + ", got " + actual);
        }
    }

    private static void deleteTree(Path root) throws IOException {
        try (java.util.stream.Stream<Path> paths = Files.walk(root)) {
            paths.sorted(Comparator.reverseOrder()).forEach(path -> {
                try {
                    Files.delete(path);
                } catch (IOException e) {
                    throw new RuntimeException(e);
                }
            });
        }
    }
}
