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
4. `logcat` from a clean reproduction:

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
adb install -r Fallout2-Mobile-chs-cht-arm64.apk
apksigner verify --verbose --print-certs Fallout2-Mobile-chs-cht-arm64.apk
```

`INSTALL_FAILED_UPDATE_INCOMPATIBLE` means an older copy was signed with a
different certificate; uninstall that test copy before installing the
official signed APK. `INSTALL_PARSE_FAILED_NO_CERTIFICATES` means the APK is
actually unsigned.

The single-screen release uses its own repository secrets:

```text
ANDROID_RELEASE_KEYSTORE_FILE_BASE64
ANDROID_RELEASE_KEYSTORE_PROPERTIES_FILE_BASE64
```

The current certificate SHA-256 is:

```text
0A:14:0D:6B:39:0F:FF:5A:31:A0:3D:AF:D8:F5:A3:81:AB:83:A1:EA:C0:E9:AF:33:32:76:29:85:88:37:CC:43
```

The dual-screen repository has a different package and signing identity
(`THOR_KEYSTORE_B64`, `THOR_KEYSTORE_PASSWORD`, alias `fallout2thor`). Reuse
is optional, not part of the single-screen release chain. GitHub cannot reveal
an existing secret value, so keep the original keystore and password backed up
outside GitHub.

The two previously built test APKs had these different v2 signing
certificates:

```
SHA-256  EB:59:20:B5:D1:76:85:F7:71:29:61:79:10:3F:8C:77:90:9D:07:E5:86:B8:49:A5:F4:4C:C0:57:B1:65:74:14
SHA-256  B4:49:9F:42:C8:C6:53:53:E0:9F:17:64:FD:99:A4:D8:15:96:C5:FE:51:1E:1E:0E:ED:F6:6A:7B:9F:54:1F:CB
```

Both subject names were `CN=Android Debug`. They therefore cannot update each
other; rotating temporary CI debug certificates are the likely cause of that
pair, to be confirmed from the workflow-run history.
