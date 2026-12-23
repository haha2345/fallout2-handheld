package com.alexbatalov.fallout2ce;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.List;

// Strict read-only provider serving only verified update APKs from the app's
// private no-backup update directory so ACTION_VIEW reliably opens the system
// package installer across domestic Android ROMs (MIUI/HyperOS, ColorOS, OriginOS,
// HarmonyOS, ZUI).
public final class UpdateFileProvider extends ContentProvider {
    static final String APK_MIME_TYPE = "application/vnd.android.package-archive";

    static String authority(String packageName) {
        return packageName + ".updates";
    }

    static Uri contentUri(String packageName, File apk) {
        return new Uri.Builder()
            .scheme("content")
            .authority(authority(packageName))
            .appendPath(apk.getName())
            .build();
    }

    static boolean isValidUpdateApkName(String name) {
        return name != null
            && name.length() <= 128
            && name.matches("v[0-9A-Za-z._-]+\\.apk")
            && !name.contains("..");
    }

    static File resolveInDir(File dir, List<String> segments) {
        if (dir == null || segments == null || segments.size() != 1) {
            return null;
        }
        String name = segments.get(0);
        if (!isValidUpdateApkName(name)) {
            return null;
        }
        try {
            File base = dir.getCanonicalFile();
            File target = new File(base, name).getCanonicalFile();
            if (!base.equals(target.getParentFile())) {
                return null;
            }
            return target;
        } catch (IOException e) {
            return null;
        }
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        File file = resolveFile(uri);
        if (file == null || !file.isFile()) {
            return null;
        }
        String[] cols = projection != null ? projection : new String[] {
            OpenableColumns.DISPLAY_NAME,
            OpenableColumns.SIZE
        };
        MatrixCursor cursor = new MatrixCursor(cols, 1);
        Object[] row = new Object[cols.length];
        for (int i = 0; i < cols.length; i++) {
            if (OpenableColumns.DISPLAY_NAME.equals(cols[i])) {
                row[i] = file.getName();
            } else if (OpenableColumns.SIZE.equals(cols[i])) {
                row[i] = file.length();
            }
        }
        cursor.addRow(row);
        return cursor;
    }

    @Override
    public String getType(Uri uri) {
        return APK_MIME_TYPE;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException();
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new FileNotFoundException("Read-only provider");
        }
        File file = resolveFile(uri);
        if (file == null || !file.isFile()) {
            throw new FileNotFoundException("Update APK not found: " + uri);
        }
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    private File resolveFile(Uri uri) {
        if (uri == null || getContext() == null) {
            return null;
        }
        return resolveInDir(UpdateManager.storageDir(getContext()), uri.getPathSegments());
    }
}
