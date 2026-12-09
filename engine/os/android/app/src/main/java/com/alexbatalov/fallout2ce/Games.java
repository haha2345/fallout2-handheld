package com.alexbatalov.fallout2ce;

import android.content.Context;
import android.os.Environment;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.RandomAccessFile;
import java.nio.channels.FileLock;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Properties;
import java.util.Set;
import java.util.concurrent.atomic.AtomicLong;

// The app's games: each one a folder of its own, as on a computer
// (files/games/<id>, the engine works in it), with the port's records of its
// saves in a private folder of its own (games/<id> in the app's private
// files). Which games there are and which one is played: the private
// "games.txt".
//
// Builds before this kept one game right in the app's folder: moved into the
// first game's folder once (renamed, nothing copied), by a journal finished at
// the next start if the app dies meanwhile.
final class Games {
    private static final String TAG = "Games";

    static final String GAMES = "games";
    private static final String REGISTRY = "games.txt";
    private static final String JOURNAL = "games-move.txt";
    private static final String LOCK = "games.lock";
    private static final String KEY_CURRENT = "current";
    private static final String KEY_GAMES = "games";
    private static final String FIRST = "1";
    // Where a game's folder is ("game.<id>.location", each game its own):
    // the app's own folder (hidden from other apps, the fastest storage; the
    // default), or its media folder ("open": file managers, sync apps such
    // as Syncthing, a computer over USB see and change it; the storage
    // between them and the app is slower). Test builds kept one place for all
    // games under "location" alone.
    private static final String KEY_LOCATION = "location";
    private static final String OPEN = "open";
    private static final String HIDDEN = "app";
    private static final String STARTING = "starting.txt";
    // Folders of a deleted game while they're deleted.
    private static final String TRASH = ".trash-";
    private static final AtomicLong TRASH_SEQUENCE = new AtomicLong();
    // A game's card for the list (game_card.cc), in its private folder.
    private static final String CARD_TEXT = "card.txt";
    private static final String CARD_PICTURE = "card.png";

    // The app's own in its folder, shared by its games (not moved into one):
    // the engine's data and the marks of a run (error_report.cc).
    private static final Set<String> APP_FILES = new HashSet<>(Arrays.asList(
        "ce.dat", GAMES, "running.txt", "problem.txt", STARTING));
    // The port's records of the saves of the game kept in the app's folder.
    private static final String[] RECORDS = {
        GameSaves.RECORDS, GameSaves.COMPOSITION, GameSaves.CHARSET };

    // The port's own settings, the same for all games (game_config.cc).
    static final String PORT_SETTINGS = "f2touch.cfg";

    static final class Game {
        final String id;
        // As on a computer: the game's files, its fallout2.cfg, its saves.
        final File folder;
        // The port's records of its saves.
        final File data;

        Game(String id, File folder, File data) {
            this.id = id;
            this.folder = folder;
            this.data = data;
        }
    }

    private Games() {
    }

    // The game played now (the first one, empty until it's imported), the
    // earlier builds' game moved into its folder first.
    static Game current(Context context) throws IOException {
        File app = context.getExternalFilesDir(null);
        if (app == null) {
            throw new IOException("no app folder");
        }
        Game game = current(app, mediaFolder(context), context.getFilesDir());
        Log.i(TAG, "game " + game.id);
        return game;
    }

    // [app]: the app's folder (Android/data/<app>/files), [data]: its
    // private one.
    static Game current(File app, File data) throws IOException {
        return current(app, null, data);
    }

    // [media]: the app's media folder (Android/media/<app>), null: none.
    static synchronized Game current(File app, File media, File data) throws IOException {
        // The game runs in the app's process and the import screen in its own.
        try (RandomAccessFile lockFile = new RandomAccessFile(new File(data, LOCK), "rw");
             FileLock ignored = lockFile.getChannel().lock()) {
            Properties registry = registry(app, data);
            String id = registry.getProperty(KEY_CURRENT, FIRST);
            Game game = new Places(app, media, data, registry).game(id);
            makeFolder(game.folder);
            makeFolder(game.data);
            return game;
        }
    }

    // The port's settings shared by all games.
    static File portSettings(Context context) {
        return new File(context.getFilesDir(), PORT_SETTINGS);
    }

    // The mark of a start under way, in the app's folder (game_card.cc):
    // the engine removes it at its main menu or in play. Still there at the
    // next start: that game failed at its start, the list of games opens.
    static File startingMark(Context context) {
        File base = context.getExternalFilesDir(null);
        return base != null ? new File(base, STARTING) : null;
    }

    // A game of the list: its folders and what the list shows of it.
    static final class Info {
        final Game game;
        // As the player named it, empty: not named (`displayName`).
        final String name;
        final long added;
        // Last started, 0: never.
        final long played;
        // In the open folder (`setOpen`).
        final boolean open;

        Info(Game game, String name, long added, long played, boolean open) {
            this.game = game;
            this.name = name;
            this.added = added;
            this.played = played;
            this.open = open;
        }
    }

    // The games there are (installed: an import cut short or under way
    // isn't one), the one played last first.
    static List<Info> list(Context context) throws IOException {
        File app = appFolder(context);
        File data = context.getFilesDir();
        List<Info> infos = new ArrayList<>();
        synchronized (Games.class) {
            try (RandomAccessFile lockFile = new RandomAccessFile(new File(data, LOCK), "rw");
                 FileLock ignored = lockFile.getChannel().lock()) {
                Properties registry = registry(app, data);
                Places places = new Places(app, mediaFolder(context), data, registry);
                for (String id : ids(registry)) {
                    Game game = places.game(id);
                    if (!GameImport.isInstalled(game.folder)) {
                        continue;
                    }
                    infos.add(new Info(game, registry.getProperty(key(id, "name"), ""),
                        number(registry, key(id, "added")), number(registry, key(id, "played")), places.isOpen(id)));
                }
            }
        }
        Collections.sort(infos, (a, b) -> a.played != b.played ? Long.compare(b.played, a.played) : Long.compare(b.added, a.added));
        return infos;
    }

    // The game of [id] (its folders, made when missing).
    static Game get(Context context, String id) throws IOException {
        return locked(context, false, (places, data, registry) -> {
            Game game = places.game(id);
            makeFolder(game.folder);
            makeFolder(game.data);
            return game;
        });
    }

    // A new game's folders, empty: the import fills them, `add` lists it.
    static Game create(Context context) throws IOException {
        return change(context, (places, data, registry) -> {
            int next = 1;
            for (String id : ids(registry)) {
                try {
                    next = Math.max(next, Integer.parseInt(id) + 1);
                } catch (NumberFormatException ignored) {
                    // Not a number: not one of ours to count.
                }
            }
            // Not over a folder an earlier attempt left, in either place.
            while (places.taken(Integer.toString(next))) {
                next++;
            }
            String id = Integer.toString(next);
            List<String> ids = ids(registry);
            ids.add(id);
            registry.setProperty(KEY_GAMES, String.join(",", ids));
            registry.setProperty(key(id, "added"), Long.toString(System.currentTimeMillis()));
            Game game = places.game(id);
            makeFolder(game.folder);
            makeFolder(game.data);
            return game;
        });
    }

    // The game of [id] imported: named [name] and the one played.
    static void add(Context context, String id, String name) throws IOException {
        change(context, (places, data, registry) -> {
            if (name != null && !name.trim().isEmpty() && registry.getProperty(key(id, "name"), "").isEmpty()) {
                registry.setProperty(key(id, "name"), uniqueName(registry, id, name.trim()));
            }
            registry.setProperty(KEY_CURRENT, id);
            return null;
        });
    }

    // The game played from now on (its start counted as played).
    static void setCurrent(Context context, String id) throws IOException {
        change(context, (places, data, registry) -> {
            registry.setProperty(KEY_CURRENT, id);
            registry.setProperty(key(id, "played"), Long.toString(System.currentTimeMillis()));
            return null;
        });
    }

    static void rename(Context context, String id, String name) throws IOException {
        change(context, (places, data, registry) -> {
            String trimmed = name.trim();
            if (trimmed.isEmpty()) {
                registry.remove(key(id, "name"));
            } else {
                registry.setProperty(key(id, "name"), uniqueName(registry, id, trimmed));
            }
            return null;
        });
    }

    // The game of [id] gone from the list at once, its folders deleted in the
    // background (renamed away first: nothing half deleted is ever seen as a
    // game). The one played: the one played last of the others, else a new
    // empty one (the import's).
    static void delete(Context context, String id) throws IOException {
        File[] trash = change(context, (places, data, registry) -> {
            List<String> ids = ids(registry);
            ids.remove(id);
            registry.setProperty(KEY_GAMES, String.join(",", ids));
            Game game = places.game(id);
            for (String field : new String[] { "name", "added", "played", KEY_LOCATION }) {
                registry.remove(key(id, field));
            }
            File folder = trashTarget(game.folder.getParentFile(), id);
            boolean movedFolder = false;
            if (game.folder.exists()) {
                if (!game.folder.renameTo(folder)) {
                    throw new IOException("not moved away: " + id);
                }
                movedFolder = true;
            }
            File dataFolder = trashTarget(new File(data, GAMES), id);
            if (game.data.exists() && !game.data.renameTo(dataFolder)) {
                if (movedFolder) {
                    // Roll back the game folder move so registry and disk stay consistent.
                    //noinspection ResultOfMethodCallIgnored
                    folder.renameTo(game.folder);
                }
                throw new IOException("records not moved away: " + id);
            }
            if (id.equals(registry.getProperty(KEY_CURRENT))) {
                String next = null;
                long latest = -1;
                for (String other : ids) {
                    long played = Math.max(number(registry, key(other, "played")), number(registry, key(other, "added")));
                    if (GameImport.isInstalled(places.game(other).folder) && played > latest) {
                        latest = played;
                        next = other;
                    }
                }
                if (next == null) {
                    next = ids.isEmpty() ? FIRST : ids.get(0);
                    if (next.equals(id)) {
                        next = FIRST;
                    }
                }
                registry.setProperty(KEY_CURRENT, next);
            }
            return places.gamesFolders();
        });
        emptyTrash(trash);
    }

    // Imports given up (folders no game was made of), copies a move cut short
    // left, and the trash (in the background).
    static void tidy(Context context) throws IOException {
        File[] games = tidy(appFolder(context), mediaFolder(context), context.getFilesDir());
        emptyTrash(games);
    }

    static File[] tidy(File app, File media, File data) throws IOException {
        return locked(app, media, data, true, (places, privateData, registry) -> {
            List<String> ids = ids(registry);
            // A game's copy in the place it is not (a move cut short, or its
            // old copy not yet away): away, deleted below — only when the
            // registered folder actually holds an installed game. If a rename
            // succeeded and the process died before the registry write, the
            // other folder holds the only copy and must not be deleted.
            for (String id : ids) {
                File folder = places.game(id).folder;
                File stale = places.otherFolder(id);
                if (stale == null || !stale.exists()) {
                    continue;
                }
                if (GameImport.isInstalled(folder)) {
                    if (!moveToTrash(stale)) {
                        warn("copy left where the game is not: " + id);
                    }
                } else if (GameImport.isInstalled(stale) && isMissingOrEmpty(folder)) {
                    if (folder.isDirectory()) {
                        //noinspection ResultOfMethodCallIgnored
                        folder.delete();
                    }
                    registry.setProperty(key(id, KEY_LOCATION), places.isOpen(id) ? HIDDEN : OPEN);
                    warn("recovered game location from other folder: " + id);
                } else {
                    warn("keeping folder in other location while registered folder is not installed: " + id);
                }
            }
            String current = registry.getProperty(KEY_CURRENT, FIRST);
            List<String> kept = new ArrayList<>();
            for (String id : ids) {
                Game game = places.game(id);
                File other = places.otherFolder(id);
                if (id.equals(current) || GameImport.isInstalled(game.folder) || (other != null && !isMissingOrEmpty(other))) {
                    kept.add(id);
                    continue;
                }
                registry.remove(key(id, "added"));
                registry.remove(key(id, "name"));
                registry.remove(key(id, "played"));
                registry.remove(key(id, KEY_LOCATION));
                File away = trashTarget(game.folder.getParentFile(), id);
                if (game.folder.exists() && !game.folder.renameTo(away)) {
                    throw new IOException("not moved away: " + id);
                }
                File dataAway = trashTarget(new File(privateData, GAMES), id);
                if (game.data.exists() && !game.data.renameTo(dataAway)) {
                    throw new IOException("records not moved away: " + id);
                }
            }
            registry.setProperty(KEY_GAMES, String.join(",", kept));
            return places.gamesFolders();
        });
    }

    // The name the list shows: the player's, else the game's version line
    // (its card, once it ran), else "Game <id>".
    static String displayName(Context context, Info info) {
        if (!info.name.isEmpty()) {
            return info.name;
        }
        String version = card(info.game).get("version");
        if (version != null && !version.isEmpty()) {
            return version;
        }
        return context.getString(R.string.games_unnamed, info.game.id);
    }

    // What the game wrote of itself for the list (game_card.cc): "version",
    // "place" of its newest save. Empty before it ran.
    static Map<String, String> card(Game game) {
        Map<String, String> values = new HashMap<>();
        File file = new File(game.data, CARD_TEXT);
        if (!file.isFile()) {
            return values;
        }
        try {
            String text = new String(GameSaves.readAll(file), StandardCharsets.UTF_8);
            for (String line : text.split("\n")) {
                int equals = line.indexOf('=');
                if (equals > 0) {
                    values.put(line.substring(0, equals), line.substring(equals + 1).trim());
                }
            }
        } catch (IOException e) {
            Log.w(TAG, "card not read", e);
        }
        return values;
    }

    // The game's picture (its main menu's), written by it at its menu.
    static File cardPicture(Game game) {
        return new File(game.data, CARD_PICTURE);
    }

    // Its files replaced: the picture made again at its next menu.
    static void forgetPicture(Game game) {
        //noinspection ResultOfMethodCallIgnored
        cardPicture(game).delete();
    }

    private interface Change<T> {
        // [places]: where each game's folders are; [data]: the app's private
        // folder.
        T apply(Places places, File data, Properties registry) throws IOException;
    }

    // Where each game's folder is (`KEY_LOCATION`).
    private static final class Places {
        final File app;
        // Null: the device has no media folder (every game in the app's).
        final File media;
        final File data;
        final Properties registry;

        Places(File app, File media, File data, Properties registry) {
            this.app = app;
            this.media = media;
            this.data = data;
            this.registry = registry;
        }

        boolean isOpen(String id) {
            return media != null && OPEN.equals(registry.getProperty(key(id, KEY_LOCATION)));
        }

        Game game(String id) {
            return Games.game(isOpen(id) ? media : app, data, id);
        }

        // [id]'s folder in the place it is not (null: no such place).
        File otherFolder(String id) {
            File other = isOpen(id) ? app : media;
            return other != null ? new File(new File(other, GAMES), id) : null;
        }

        // A folder of [id] somewhere (an earlier attempt's).
        boolean taken(String id) {
            return new File(new File(app, GAMES), id).exists()
                || (media != null && new File(new File(media, GAMES), id).exists())
                || new File(new File(data, GAMES), id).exists();
        }

        // Where games' folders are (their trash too), the private ones too.
        File[] gamesFolders() {
            List<File> folders = new ArrayList<>();
            folders.add(new File(app, GAMES));
            if (media != null) {
                folders.add(new File(media, GAMES));
            }
            folders.add(new File(data, GAMES));
            return folders.toArray(new File[0]);
        }
    }

    // [change] of the registry under the lock, written after.
    private static <T> T change(Context context, Change<T> change) throws IOException {
        return locked(context, true, change);
    }

    private static synchronized <T> T locked(Context context, boolean write, Change<T> change) throws IOException {
        return locked(appFolder(context), mediaFolder(context), context.getFilesDir(), write, change);
    }

    private static synchronized <T> T locked(File app, File media, File data, boolean write, Change<T> change) throws IOException {
        try (RandomAccessFile lockFile = new RandomAccessFile(new File(data, LOCK), "rw");
             FileLock ignored = lockFile.getChannel().lock()) {
            Properties registry = registry(app, data);
            T result = change.apply(new Places(app, media, data, registry), data, registry);
            if (write) {
                write(registry, new File(data, REGISTRY));
            }
            return result;
        }
    }

    // The app's primary media folder (Android/media/<app>): the app writes it
    // as its own, other apps with access to all files read it. Locked to index 0
    // (primary emulated storage) when mounted so removable microSD cards never
    // silently split or fork open game folders. Null: none.
    static File mediaFolder(Context context) {
        File[] folders = context.getExternalMediaDirs();
        if (folders == null || folders.length == 0 || folders[0] == null) {
            return null;
        }
        if (!Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(folders[0]))) {
            return null;
        }
        return folders[0];
    }

    // The game of [id] is in the open folder (`setOpen`).
    static boolean isOpen(Context context, String id) throws IOException {
        return locked(context, false, (places, data, registry) -> places.isOpen(id));
    }

    // The device has an open folder for games.
    static boolean canOpen(Context context) {
        return mediaFolder(context) != null;
    }

    interface Progress {
        void update(long done, long total);
    }

    static final class NoSpaceException extends IOException {
        final long needed;

        NoSpaceException(long needed) {
            super("no space: " + needed);
            this.needed = needed;
        }
    }

    // The game of [id]'s folder moved to the open folder ([open]) or back
    // into the app's: renamed where the system lets (one storage), else
    // copied (the free space checked first; names as bytes, FileTree), the
    // old copy deleted in the background once the registry says where it is.
    // A failure puts a renamed folder back and moves a copy away; if a rename
    // is cut short by the app's end before the registry write, `tidy` keeps
    // the moved game instead of deleting it. The game must not run. Not on
    // the main thread.
    static void setOpen(Context context, String id, boolean open, Progress progress) throws IOException {
        setOpen(appFolder(context), mediaFolder(context), context.getFilesDir(), id, open, progress);
    }

    static void setOpen(File app, File media, File data, String id, boolean open, Progress progress) throws IOException {
        if (open && media == null) {
            throw new IOException("no media folder");
        }
        Set<File> trash = new LinkedHashSet<>();
        try {
            synchronized (Games.class) {
                try (RandomAccessFile lockFile = new RandomAccessFile(new File(data, LOCK), "rw");
                     FileLock ignored = lockFile.getChannel().lock()) {
                    Properties registry = registry(app, data);
                    Places places = new Places(app, media, data, registry);
                    if (places.isOpen(id) == open) {
                        return;
                    }
                    File source = places.game(id).folder;
                    File target = new File(new File(open ? media : app, GAMES), id);
                    makeFolder(target.getParentFile());
                    if (open) {
                        // Not pictures or music for the phone's gallery and players.
                        File noMedia = new File(media, ".nomedia");
                        if (!noMedia.exists() && !noMedia.createNewFile()) {
                            throw new IOException("no .nomedia");
                        }
                    }
                    // A copy of a move cut short: away, deleted in the background.
                    // Never discard an installed game at [target] when [source]
                    // does not hold an installed copy (e.g. process killed right
                    // after renameTo and before registry write).
                    boolean alreadyMoved = false;
                    if (target.exists()) {
                        if (!GameImport.isInstalled(source) && GameImport.isInstalled(target)) {
                            if (isMissingOrEmpty(source)) {
                                if (source.isDirectory()) {
                                    //noinspection ResultOfMethodCallIgnored
                                    source.delete();
                                }
                                alreadyMoved = true;
                            } else {
                                throw new IOException("target holds installed game: " + id);
                            }
                        } else {
                            if (!moveToTrash(target)) {
                                throw new IOException("old copy stays: " + id);
                            }
                            trash.add(target.getParentFile());
                        }
                    }

                    boolean renamed = false;
                    boolean copied = false;
                    if (!alreadyMoved && source.exists()) {
                        if (source.renameTo(target)) {
                            renamed = true;
                        } else {
                            long total = size(source);
                            long needed = total + 64L * 1024 * 1024;
                            if (target.getParentFile().getUsableSpace() < needed) {
                                throw new NoSpaceException(needed - target.getParentFile().getUsableSpace());
                            }
                            try {
                                FileTree.copy(source, target, copiedNow -> {
                                    if (progress != null) {
                                        progress.update(copiedNow, total);
                                    }
                                });
                            } catch (IOException | RuntimeException | Error e) {
                                // As it was: the copy away, deleted in the background.
                                moveToTrash(target);
                                trash.add(target.getParentFile());
                                throw e;
                            }
                            copied = true;
                            if (progress != null) {
                                try {
                                    progress.update(total, total);
                                } catch (RuntimeException | Error e) {
                                    moveToTrash(target);
                                    trash.add(target.getParentFile());
                                    throw e;
                                }
                            }
                        }
                    }

                    try {
                        registry.setProperty(key(id, KEY_LOCATION), open ? OPEN : HIDDEN);
                        write(registry, new File(data, REGISTRY));
                    } catch (IOException | RuntimeException | Error e) {
                        if (renamed) {
                            try {
                                if (!target.renameTo(source)) {
                                    warn("rollback rename failed: " + id);
                                }
                            } catch (RuntimeException ignoredRollback) {
                                // Never mask the original failure.
                            }
                        } else if (copied) {
                            try {
                                if (moveToTrash(target)) {
                                    trash.add(target.getParentFile());
                                }
                            } catch (RuntimeException ignoredRollback) {
                                // Never mask the original failure.
                            }
                        }
                        throw e;
                    }
                    if (copied && moveToTrash(source)) {
                        trash.add(source.getParentFile());
                    }
                }
            }
        } finally {
            if (!trash.isEmpty()) {
                emptyTrash(trash.toArray(new File[0]));
            }
        }
    }

    private static boolean isMissingOrEmpty(File folder) {
        if (!folder.exists()) {
            return true;
        }
        if (!folder.isDirectory()) {
            return false;
        }
        String[] children = folder.list();
        return children != null && children.length == 0;
    }

    private static void warn(String message) {
        try {
            Log.w(TAG, message);
        } catch (RuntimeException ignored) {
            // Android's Log is a stub in plain JVM unit tests.
        }
    }

    static File trashTarget(File parent, String name) {
        return new File(parent, TRASH + name + "-" + System.currentTimeMillis() + "-" + TRASH_SEQUENCE.incrementAndGet());
    }

    // [folder] renamed away in its own folder (`TRASH`): gone at once for
    // the games, deleted later (`emptyTrash`).
    static boolean moveToTrash(File folder) {
        File away = trashTarget(folder.getParentFile(), folder.getName());
        return folder.renameTo(away);
    }

    static long size(File file) {
        return FileTree.size(file);
    }

    private static Properties registry(File app, File data) throws IOException {
        Properties registry = read(new File(data, REGISTRY));
        File journal = new File(data, JOURNAL);
        if (registry == null || journal.isFile()) {
            registry = moveOldGame(app, data, journal, registry);
        }
        // Test builds' one place for all games: each game's own (kept when
        // the registry is written next).
        String all = registry.getProperty(KEY_LOCATION);
        if (all != null) {
            for (String id : ids(registry)) {
                if (registry.getProperty(key(id, KEY_LOCATION)) == null) {
                    registry.setProperty(key(id, KEY_LOCATION), all);
                }
            }
            registry.remove(KEY_LOCATION);
        }
        return registry;
    }

    private static File appFolder(Context context) throws IOException {
        File app = context.getExternalFilesDir(null);
        if (app == null) {
            throw new IOException("no app folder");
        }
        return app;
    }

    // [base]: the folder holding "games".
    private static Game game(File base, File data, String id) {
        return new Game(id, new File(new File(base, GAMES), id), new File(new File(data, GAMES), id));
    }

    private static List<String> ids(Properties registry) {
        List<String> ids = new ArrayList<>();
        for (String id : registry.getProperty(KEY_GAMES, "").split(",")) {
            if (!id.trim().isEmpty()) {
                ids.add(id.trim());
            }
        }
        return ids;
    }

    private static String key(String id, String field) {
        return "game." + id + "." + field;
    }

    private static long number(Properties registry, String key) {
        try {
            return Long.parseLong(registry.getProperty(key, "0"));
        } catch (NumberFormatException e) {
            return 0;
        }
    }

    // [name], "[name] (2)" when another game has it.
    static String uniqueName(Properties registry, String id, String name) {
        Set<String> taken = new HashSet<>();
        for (String other : ids(registry)) {
            if (!other.equals(id)) {
                taken.add(registry.getProperty(key(other, "name"), "").toLowerCase(Locale.ROOT));
            }
        }
        String candidate = name;
        for (int number = 2; taken.contains(candidate.toLowerCase(Locale.ROOT)); number++) {
            candidate = name + " (" + number + ")";
        }
        return candidate;
    }

    // The folders moved away (`TRASH`) deleted, in the background: a game is
    // a few thousand files.
    private static void emptyTrash(File... folders) {
        new Thread(() -> emptyTrashNow(folders), "games-trash").start();
    }

    static void emptyTrashNow(File... folders) {
        for (File folder : folders) {
            File[] entries = folder.listFiles();
            if (entries == null) {
                continue;
            }
            for (File entry : entries) {
                if (entry.getName().startsWith(TRASH)) {
                    deleteTree(entry);
                }
            }
        }
    }

    private static void deleteTree(File file) {
        if (!FileTree.delete(file)) {
            warn("not all deleted: " + file.getName());
        }
    }

    // The app's folder of an earlier build as the first game: everything but
    // the app's own into its folder, the records of its saves into its
    // private one. A new install gets the first game's folders empty.
    private static Properties moveOldGame(File app, File data, File journal, Properties registry) throws IOException {
        String id = journal.isFile() ? GameFiles.readText(journal).trim() : FIRST;
        if (id.isEmpty()) {
            id = FIRST;
        }
        if (!journal.isFile()) {
            writeAtomically(journal, id + "\n");
        }

        File folder = new File(new File(app, GAMES), id);
        makeFolder(folder);
        File[] entries = app.listFiles();
        if (entries != null) {
            for (File entry : entries) {
                if (APP_FILES.contains(entry.getName())) {
                    continue;
                }
                move(entry, new File(folder, entry.getName()));
            }
        }
        File gameData = new File(new File(data, GAMES), id);
        makeFolder(gameData);
        for (String name : RECORDS) {
            File record = new File(data, name);
            if (record.exists()) {
                move(record, new File(gameData, name));
            }
        }

        if (registry == null) {
            registry = new Properties();
            registry.setProperty(KEY_CURRENT, id);
            registry.setProperty(KEY_GAMES, id);
            registry.setProperty("game." + id + ".added", Long.toString(System.currentTimeMillis()));
            write(registry, new File(data, REGISTRY));
        }
        if (!journal.delete() && journal.exists()) {
            throw new IOException("journal not removed");
        }
        return registry;
    }

    // A rename in one storage. Done before (the journal finished again): the
    // source is gone.
    private static void move(File from, File to) throws IOException {
        if (to.exists()) {
            throw new IOException("already there: " + to.getName());
        }
        if (!from.renameTo(to)) {
            throw new IOException("not moved: " + from.getName());
        }
    }

    private static void makeFolder(File folder) throws IOException {
        if (!folder.isDirectory() && !folder.mkdirs()) {
            throw new IOException("no folder " + folder.getName());
        }
    }

    private static Properties read(File file) throws IOException {
        if (!file.isFile()) {
            return null;
        }
        Properties properties = new Properties();
        try (InputStream in = new FileInputStream(file)) {
            properties.load(new InputStreamReader(in, StandardCharsets.UTF_8));
        }
        return properties;
    }

    private static void write(Properties properties, File file) throws IOException {
        File temporary = new File(file.getPath() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(temporary)) {
            OutputStreamWriter writer = new OutputStreamWriter(out, StandardCharsets.UTF_8);
            properties.store(writer, "F2 Touch games (Games.java)");
            writer.flush();
            out.getFD().sync();
        }
        replaceFile(temporary, file);
    }

    private static void writeAtomically(File file, String text) throws IOException {
        File temporary = new File(file.getPath() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(temporary)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        }
        replaceFile(temporary, file);
    }

    private static void replaceFile(File temporary, File file) throws IOException {
        if (temporary.renameTo(file)) {
            return;
        }
        // POSIX replaces atomically above; Windows does not overwrite an
        // existing target with File.renameTo (relevant to JVM unit tests).
        if (file.isFile()) {
            File backup = new File(file.getPath() + ".bak");
            //noinspection ResultOfMethodCallIgnored
            backup.delete();
            if (file.renameTo(backup)) {
                if (temporary.renameTo(file)) {
                    //noinspection ResultOfMethodCallIgnored
                    backup.delete();
                    return;
                }
                //noinspection ResultOfMethodCallIgnored
                backup.renameTo(file);
            }
        }
        throw new IOException("not written: " + file.getName());
    }
}
