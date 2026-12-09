package com.alexbatalov.fallout2ce;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

// Games: the games' folders, an earlier build's game moved into the first
// one, on files of a temporary folder.
public class GamesTest {
    @Rule
    public TemporaryFolder temporary = new TemporaryFolder();

    private static void write(File file, String text) throws IOException {
        File folder = file.getParentFile();
        if (folder != null && !folder.isDirectory() && !folder.mkdirs()) {
            throw new IOException("no folder");
        }
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        }
    }

    private static String read(File file) throws IOException {
        return GameFiles.readText(file);
    }

    private static String[] names(File folder) {
        String[] names = folder.list();
        if (names == null) {
            return new String[0];
        }
        Arrays.sort(names);
        return names;
    }

    // An earlier build's app folder: the game, its saves, the app's own.
    private File[] oldLayout() throws IOException {
        File app = temporary.newFolder("app");
        File data = temporary.newFolder("data");
        write(new File(app, "master.dat"), "master");
        write(new File(app, "critter.dat"), "critter");
        write(new File(app, "fallout2.cfg"), "[touch]\nfont=1\n");
        write(new File(app, "data/SAVEGAME/SLOT01/SAVE.DAT"), "save");
        write(new File(app, "mods/rpu.dat"), "rpu");
        write(new File(app, "actions.log"), "log");
        write(new File(app, "ce.dat/fonts/a.ttf"), "font");
        write(new File(app, "running.txt"), "run");
        write(new File(app, "problem.txt"), "problem");
        write(new File(data, "saves.txt"), "records");
        write(new File(data, "game-composition.txt"), "composition");
        write(new File(data, "game-charset.txt"), "cp1251");
        return new File[] { app, data };
    }

    @Test
    public void movesAnEarlierBuildsGameIntoTheFirstFolder() throws IOException {
        File[] layout = oldLayout();
        File app = layout[0];
        File data = layout[1];

        Games.Game game = Games.current(app, data);

        assertEquals("1", game.id);
        assertEquals(new File(app, "games/1"), game.folder);
        assertEquals(new File(data, "games/1"), game.data);
        // The app's own stay, everything else is the game's.
        assertArrayEquals(new String[] { "ce.dat", "games", "problem.txt", "running.txt" }, names(app));
        assertArrayEquals(new String[] { "actions.log", "critter.dat", "data", "fallout2.cfg", "master.dat", "mods" }, names(game.folder));
        assertEquals("save", read(new File(game.folder, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertEquals("rpu", read(new File(game.folder, "mods/rpu.dat")));
        assertEquals("records", read(new File(game.data, "saves.txt")));
        assertEquals("composition", read(new File(game.data, "game-composition.txt")));
        assertEquals("cp1251", read(new File(game.data, "game-charset.txt")));
        assertFalse(new File(data, "saves.txt").exists());
        assertFalse(new File(data, "games-move.txt").exists());
        assertTrue(GameImport.isInstalled(game.folder));
    }

    @Test
    public void staysPutOnceMoved() throws IOException {
        File[] layout = oldLayout();
        Games.Game first = Games.current(layout[0], layout[1]);
        // A file the game made later in its folder stays there.
        write(new File(first.folder, "data/SAVEGAME/SLOT02/SAVE.DAT"), "second");

        Games.Game again = Games.current(layout[0], layout[1]);

        assertEquals(first.folder, again.folder);
        assertEquals("second", read(new File(again.folder, "data/SAVEGAME/SLOT02/SAVE.DAT")));
        assertArrayEquals(new String[] { "ce.dat", "games", "problem.txt", "running.txt" }, names(layout[0]));
    }

    @Test
    public void aNewInstallGetsAnEmptyFirstGame() throws IOException {
        File app = temporary.newFolder("app");
        File data = temporary.newFolder("data");
        write(new File(app, "ce.dat/fonts/a.ttf"), "font");

        Games.Game game = Games.current(app, data);

        assertEquals("1", game.id);
        assertTrue(game.folder.isDirectory());
        assertEquals(0, names(game.folder).length);
        assertFalse(GameImport.isInstalled(game.folder));
    }

    @Test
    public void finishesAMoveCutShort() throws IOException {
        File[] layout = oldLayout();
        File app = layout[0];
        File data = layout[1];
        // The app died after moving a part: the journal says where to.
        write(new File(data, "games-move.txt"), "1\n");
        File folder = new File(app, "games/1");
        assertTrue(folder.mkdirs());
        assertTrue(new File(app, "master.dat").renameTo(new File(folder, "master.dat")));
        assertTrue(new File(app, "data").renameTo(new File(folder, "data")));

        Games.Game game = Games.current(app, data);

        assertEquals(folder, game.folder);
        assertArrayEquals(new String[] { "actions.log", "critter.dat", "data", "fallout2.cfg", "master.dat", "mods" }, names(folder));
        assertEquals("records", read(new File(game.data, "saves.txt")));
        assertFalse(new File(data, "games-move.txt").exists());
        assertTrue(new File(data, "games.txt").isFile());
    }

    // Each game has its own place: the test builds' one place for all games
    // ("location") becomes each game's; a game of the open folder is found
    // there, one of the app's in the app's folder.
    @Test
    public void eachGameHasItsOwnPlace() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");
        write(new File(data, "games.txt"), "current=2\ngames=1,2\nlocation=open\ngame.2.location=app\n");

        Games.Game second = Games.current(app, media, data);
        assertEquals("2", second.id);
        assertEquals(new File(app, "games/2"), second.folder);

        write(new File(data, "games.txt"), "current=1\ngames=1,2\nlocation=open\ngame.2.location=app\n");
        Games.Game first = Games.current(app, media, data);
        assertEquals(new File(media, "games/1"), first.folder);
        assertTrue(first.folder.isDirectory());

        // No media folder on the device: every game in the app's.
        Games.Game none = Games.current(app, null, data);
        assertEquals(new File(app, "games/1"), none.folder);
    }

    private static void installGame(File folder, String saveContent) throws IOException {
        write(new File(folder, "master.dat"), "master");
        write(new File(folder, "critter.dat"), "critter");
        write(new File(folder, "data/SAVEGAME/SLOT01/SAVE.DAT"), saveContent);
    }

    @Test
    public void setOpenRollsBackRenamedFolderWhenRegistryWriteFails() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");
        File source = new File(app, "games/1");
        File target = new File(media, "games/1");
        installGame(source, "hero-save");
        write(new File(data, "games.txt"), "current=1\ngames=1\n");

        // A directory at games.txt.tmp makes write(registry) fail reliably on
        // all platforms after source.renameTo(target) has already succeeded.
        File blocker = new File(data, "games.txt.tmp");
        assertTrue(blocker.mkdirs());

        try {
            Games.setOpen(app, media, data, "1", true, null);
            fail("expected IOException when registry write fails");
        } catch (IOException expected) {
            // Expected failure.
        }

        // The renamed game and its save must be rolled back to source.
        assertTrue(GameImport.isInstalled(source));
        assertEquals("hero-save", read(new File(source, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertFalse(target.exists());
        assertEquals(source, Games.current(app, media, data).folder);
    }

    @Test
    public void setOpenMovesGameBetweenAppAndMedia() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");
        File hidden = new File(app, "games/1");
        File open = new File(media, "games/1");
        installGame(hidden, "save-v1");
        write(new File(data, "games.txt"), "current=1\ngames=1\n");

        Games.setOpen(app, media, data, "1", true, null);
        assertFalse(hidden.exists());
        assertTrue(GameImport.isInstalled(open));
        assertEquals("save-v1", read(new File(open, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertTrue(new File(media, ".nomedia").isFile());
        assertEquals(open, Games.current(app, media, data).folder);

        Games.setOpen(app, media, data, "1", false, null);
        assertFalse(open.exists());
        assertTrue(GameImport.isInstalled(hidden));
        assertEquals("save-v1", read(new File(hidden, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertEquals(hidden, Games.current(app, media, data).folder);
    }

    @Test
    public void tidyKeepsOnlyCopyInOtherFolderWhenRegisteredFolderIsEmpty() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");

        // Simulate process killed after source.renameTo(target) and before
        // writing games.txt: registry still says game 1 is in app/ (empty) and
        // non-current game 2 is in app/ (missing), while the only copies live
        // in media/.
        File emptySource = new File(app, "games/1");
        assertTrue(emptySource.mkdirs());
        File onlyCopy1 = new File(media, "games/1");
        installGame(onlyCopy1, "save-game-1");

        File onlyCopy2 = new File(media, "games/2");
        installGame(onlyCopy2, "save-game-2");
        write(new File(data, "games/2/saves.txt"), "records-2");

        write(new File(data, "games.txt"), "current=1\ngames=1,2\ngame.1.location=app\ngame.2.location=app\n");

        File[] trashRoots = Games.tidy(app, media, data);
        Games.emptyTrashNow(trashRoots);

        // Neither game's only copy in otherFolder may be deleted.
        assertTrue(GameImport.isInstalled(onlyCopy1));
        assertEquals("save-game-1", read(new File(onlyCopy1, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertTrue(GameImport.isInstalled(onlyCopy2));
        assertEquals("save-game-2", read(new File(onlyCopy2, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertEquals("records-2", read(new File(data, "games/2/saves.txt")));

        // Location is recovered so Games.current resolves to the intact copy.
        assertEquals(onlyCopy1, Games.current(app, media, data).folder);
    }

    @Test
    public void tidyKeepsOtherFolderWhenRegisteredFolderIsUninstalledAndNonEmpty() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");

        // Registered folder is non-empty but not installed (e.g. partial files),
        // while otherFolder holds a copy: tidy must not delete otherFolder.
        File partial = new File(app, "games/1");
        write(new File(partial, "fallout2.cfg"), "[system]\nlanguage=chs\n");
        File other = new File(media, "games/1");
        installGame(other, "kept-save");
        write(new File(data, "games.txt"), "current=1\ngames=1\ngame.1.location=app\n");

        File[] trashRoots = Games.tidy(app, media, data);
        Games.emptyTrashNow(trashRoots);

        assertTrue(new File(partial, "fallout2.cfg").isFile());
        assertTrue(GameImport.isInstalled(other));
        assertEquals("kept-save", read(new File(other, "data/SAVEGAME/SLOT01/SAVE.DAT")));
    }

    @Test
    public void tidyRemovesStaleCopyWhenRegisteredFolderIsInstalled() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");

        File registered = new File(app, "games/1");
        installGame(registered, "active-save");
        File stale = new File(media, "games/1");
        write(new File(stale, "master.dat"), "stale-master");
        write(new File(stale, "leftover.txt"), "leftover");
        write(new File(data, "games.txt"), "current=1\ngames=1\ngame.1.location=app\n");

        File[] trashRoots = Games.tidy(app, media, data);
        Games.emptyTrashNow(trashRoots);

        assertTrue(GameImport.isInstalled(registered));
        assertEquals("active-save", read(new File(registered, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertFalse(stale.exists());
        assertEquals(0, names(new File(media, "games")).length);
    }

    @Test
    public void setOpenDoesNotDiscardOnlyCopyAlreadyAtTarget() throws IOException {
        File app = temporary.newFolder("app");
        File media = temporary.newFolder("media");
        File data = temporary.newFolder("data");

        File emptySource = new File(app, "games/1");
        assertTrue(emptySource.mkdirs());
        File target = new File(media, "games/1");
        installGame(target, "recovered-save");
        write(new File(data, "games.txt"), "current=1\ngames=1\ngame.1.location=app\n");

        Games.setOpen(app, media, data, "1", true, null);

        assertTrue(GameImport.isInstalled(target));
        assertEquals("recovered-save", read(new File(target, "data/SAVEGAME/SLOT01/SAVE.DAT")));
        assertEquals(target, Games.current(app, media, data).folder);
    }

    @Test
    public void moveToTrashProducesUniqueTargetsWithinSameMillisecond() throws IOException {
        File parent = temporary.newFolder("trash-parent");
        for (int index = 0; index < 8; index++) {
            File folder = new File(parent, "1");
            write(new File(folder, "marker.txt"), "copy-" + index);
            assertTrue("moveToTrash failed on iteration " + index, Games.moveToTrash(folder));
            assertFalse(folder.exists());
        }
        String[] trashed = names(parent);
        assertEquals(8, trashed.length);
        for (String entry : trashed) {
            assertTrue(entry, entry.startsWith(".trash-1-"));
        }
        Games.emptyTrashNow(parent);
        assertEquals(0, names(parent).length);
    }
}
