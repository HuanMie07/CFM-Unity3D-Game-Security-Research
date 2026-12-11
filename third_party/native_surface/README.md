# Native Android surface bridge

Reference supplied by the user: `Top-Kernel-main/app/src/main/core-native/include/native_surface/ANativeWindowCreator.h`. The Bzi-Han / AFan4724 AndroidSurfaceImgui attribution is retained. No separate license grant was present in the supplied reference.

## Runtime selection (surface-compat-r3)

This reduced ARM64 private-ABI adapter discovers the display, creates an ordinary RGBA buffer layer and releases its window/control references. It selects `createSurface` by **available exported symbols**, not by a particular device model or the human-readable Android release string:

| Export family | Intended platform |
|---|---|
| `gui::LayerMetadata` by value | AOSP Android 14–16 |
| `const gui::LayerMetadata&` | AOSP Android 17 |
| Older metadata/parent variants | Retained legacy candidates; not claimed as validated devices |

Display discovery uses physical display tokens, then an internal/built-in display fallback. Invalid dimensions, rotation or layer stack are rejected. Where exported, the selected display's layer stack is applied explicitly.

There is **no `WindowInfoHandle` allocation, no hardcoded `WindowInfo` size/field offset and no `setInputWindowInfo` dependency**. AOSP SurfaceFlinger assigns `NO_INPUT_CHANNEL` to buffer layers without input info. The layer is initially hidden; one transaction sets its z-order, trusted-overlay state and visibility. Trusted-overlay state prevents this root-owned no-input layer from being treated as an untrusted touch occluder. Both the boolean and enum transaction overloads are handled (`TrustedOverlay::ENABLED = 2`). If neither export is present, creation fails with a specific diagnostic rather than showing an input-blocking layer.

No secure/capture-exclusion flags, display mirroring, blur, input injection, driver or authentication functionality is included here.

## Integration and diagnostics

Dependencies: C++17, Android ARM64 NDK, `android`, `log`, `dl`, and dynamically resolved `/system/lib64/libgui.so` and `/system/lib64/libutils.so`. Compile `src/platform/android_surface.cpp`; EGL lifecycle remains with the application.

`surface_error()` reports the exact library/symbol/composer/display/create/validate/apply/get-surface failure. `surface_description()` reports the selected export family. The application reports EGL errors at the actual failing call, not through a later unrelated `eglGetError()`.

Run the packaged program with `--surface-check` for a two-second transparent-frame check using the **production** graphics path. It does not authenticate, attach a driver, read the game or inject input. See `docs/surface_compatibility.md` for shareable reports and evidence sources.

## Verification and remaining private ABI

Host tests inject exported-symbol fixtures into this exact header. They cover the 14–17 create-surface families, both trusted overloads, missing WindowInfo symbols, release-string independence, display fallback, hidden/trusted/show ordering and failure cleanup. These are unit tests, **not Android ROM emulation**.

On the connected Lenovo TB322FC, Android 16 / SDK 36, the production `--surface-check` created a 3040 × 1904 surface, completed EGL submissions and released the layer. InputDispatcher reported `NO_INPUT_CHANNEL | TRUSTED_OVERLAY`, an empty touchable region and a null token. The layer disappeared after exit. This is an Android 16 device result, not a claim about every OEM or Android 14/15/17 device.

The adapter still uses ARM64 `sp<T>` return conventions, opaque composer/transaction storage and the reference's `Surface` to `ANativeWindow` base adjustment. Composer/transaction objects live for process lifetime to retain the reference's OEM teardown workaround; individual windows and surface controls are released. These are private interfaces with no stable all-OEM guarantee. Unknown/private-ABI failures need the exact ROM diagnostic and a targeted reproduction, not a device-model whitelist or a false success report.
