# Android CJK diagnosis

The two supplied game archives were checked locally. The archives themselves
are not committed:

- Simplified archive: uses `[system] language=chs` and `data/Text/CHS`.
- Traditional archive: uses `[system] language=cht`; its `master.dat` contains
  `TEXT/CHT`.

The import scanner and install plan were run against both archive listings.
Traditional was recognized as `cht` (69 copied files); Simplified was
recognized as `chs` (16,542 copied files). A Traditional crash after the
import still needs the native or Java crash stack from the device.

Minimum evidence for the next diagnosis:

1. Which step fails: archive scanning, copying, first launch, loading a save,
   or opening a specific screen.
2. The Android version, device model, and CPU ABI.
3. A screenshot or short screen recording of the failing step.
4. Offline diagnostic logs exported via **Settings → About → Share diagnostic logs**
   (stored under `/sdcard/Android/media/io.github.imbaner.fallout2ce/logs/`), or
   `logcat` from a clean reproduction when connected to a PC:

   ```sh
   adb logcat -c
   # Repeat the import and the first launch until the app exits.
   adb logcat -d -v threadtime > fallout-logcat.txt
   ```

5. The app version from Settings → About, and the exact `[system] language`
   value. A directory listing of the installed game helps when the two
   language spellings or TEXT locations differ from the supplied packages.

Signing failures need the exact installer output instead:

```sh
adb install -r Fallout2-Handheld-HF162D-v1.1.0-arm64.apk
apksigner verify --min-sdk-version 24 --verbose --print-certs Fallout2-Handheld-HF162D-v1.1.0-arm64.apk
```

`INSTALL_FAILED_UPDATE_INCOMPATIBLE` means an older copy was signed with a
different certificate; uninstall that test copy before installing the
official signed APK. `INSTALL_PARSE_FAILED_NO_CERTIFICATES` means the APK is
actually unsigned.

The official `haha2345/fallout2-handheld` release uses repository secrets:

```text
ANDROID_RELEASE_KEYSTORE_FILE_BASE64
ANDROID_RELEASE_KEYSTORE_PROPERTIES_FILE_BASE64
```

The current release certificate SHA-256 (`CN=Fallout 2 Handheld`) is:

```text
0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e
```

GitHub cannot reveal an existing secret value, so keep the original keystore
and password backed up offline outside GitHub (never commit
`engine/.android-signing/`).

### Historical upstream note

Before merging into `haha2345/fallout2-handheld`, earlier upstream test builds
signed with rotating `CN=Android Debug` CI keys could not update each other and
required uninstalling once before installing a persistent-key release.
