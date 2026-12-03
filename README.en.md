# IOS2Android

[简体中文](README.md) | **English**

IOS2Android converts ARM64 iOS applications into Android APKs. It embeds the original ARM64 code in an ELF binary and runs it with a compatibility runtime. The runtime implements a subset of Darwin, Objective-C, and iOS framework interfaces, with an Android host providing windows, input, networking, and audio. Metal uses a Vulkan backend; shader translation and application packaging take place at build time.

The project is under development. **Support for iOS APIs and their translation to Android is incomplete.** Compatibility depends on the APIs, binary format, and shaders used by an application. Each application version needs adaptation and validation. A successful build does not guarantee that every feature works.

## Project layout

```text
IOS2Android/
├── porter/                    Offline build tools
│   ├── __main__.py            CLI entry point
│   ├── build.py               Configuration, adapter loading, and build pipeline
│   ├── files.py               File operations and caching
│   ├── bundle/                IPA metadata, fonts, NIB, and CoreUI resources
│   ├── image/                 Mach-O processing, binary patches, interface indexing, and unwind data
│   ├── shaders/               Metal/AIR/GLSL parsing, translation, and packaging
│   └── android/               Compilation, APK packaging, and signing
├── runtime/                   Compatibility runtime
│   ├── core/                  Darwin ABI, Objective-C, scheduling, and object lifetimes
│   ├── frameworks/            iOS framework interfaces
│   ├── backends/vulkan/       GPU commands, resources, pipelines, and presentation
│   ├── contracts/             Metal descriptor definitions
│   ├── include/i2a/           Runtime extension API
│   ├── diagnostics/           Runtime diagnostics
│   └── support/               Texture decoding and other support code
├── host/android/              Android host
│   ├── java/                  Activity and platform interfaces
│   ├── res/                   Styles and resources
│   └── templates/             AndroidManifest template
├── pyproject.toml             Python project and dependency configuration
├── LICENSE                    Noncommercial license
├── NOTICE                     Attribution and source notices
├── README.md                  Chinese README
└── README.en.md               English README
```

## Related projects

| Project | Description and reference |
|---|---|
| [nx2android](https://github.com/shirai91/nx2android) | Ports Nintendo Switch software to Android. A reference for the offline build pipeline and host architecture. |
| [Maclator](https://github.com/linuxkid473/maclator) | A macOS compatibility project. A reference for precomputed ABI and descriptor metadata, and resource lifetime management. |
| [CARParser](https://github.com/Timac/CARParser) | A parser for Apple CoreUI `.car` resources. A reference for resource formats and field definitions. |

## Building

The build environment is Windows with Python 3.11+, a JDK, Android NDK r27d, SDK Build Tools 35 and API 35. Python dependencies are listed in `pyproject.toml`. External JSON configuration supplies native dependencies, shader tools, Android package information and signing credentials. Toolchains and dependencies must be installed separately.

Inputs must contain supported, unencrypted ARM64 Mach-O binaries. Run from the repository root:

```bash
python -B -m porter inspect ../local/app.ipa
python -B -m porter build ../local/app.ipa   --workspace ../local   --config ../local/config.json   --variant dev
```

Commands include `inspect`, `build`, `check-core` and `shader`; run `python -B -m porter --help` for complete options. `check-core` compiles only the core runtime. Select variants with `--variant dev|release|all`. Dev enables Android debugging; release disables it.

The shared layer implements platform behavior. External adapters provide application patches, third-party SDK bridges, resource replacements and specialized shader rules; load one with `--adapter ../local/adapters/app`. Keep IPAs, toolchains, configuration, signing keys, adapters and build outputs outside the repository.

Without specialized shader rules, the builder attempts to extract AIR from bundled `.metallib` files, translate supported entries and validate SPIR-V. Unknown encodings or unsupported instructions stop the build. Dev configurations used for startup diagnosis may explicitly enable `android.host.allow_incomplete_shaders`; untranslated libraries return errors when used. Release builds require completed translation.

Resources are normally read directly from the APK, with real file paths supplied on demand. Optional `textures` settings support build-time PVR3 PVRTC1-to-ETC2 conversion, requiring the corresponding Python extra and application support for the target format.

APKs are written to `out/<application-id>/<CFBundleVersion>/dev|release/` in the external workspace. Build caches reside in `build/`, isolated by version and variant. Adapters may select APK filenames. Each process launch replaces `Android/data/<package>/files/crash.log`, then appends exceptions and crashes. Use symbols from the matching build for diagnosis.

## Compatibility

The runtime targets ARM64 Android 9 and later. Platform services and graphics capabilities depend on Android versions, device services and Vulkan drivers. Successful builds still require startup, interaction and rendering validation on target devices.

- **Binaries and languages:** ARM64 Mach-O, multiple dependency images, Objective-C dispatch, reflection and message forwarding. Encrypted images, chained fixups, runtime loading of new images and complete Swift bridging remain unsupported.
- **Foundation:** Containers, strings, KVC/KVO, keyed archives, calendars, progress and operation queues. Some native subclasses, legacy archives and concurrent lifetime semantics remain incomplete.
- **UIKit:** Scenes, NIBs, constraints, traits, navigation, gestures, TextKit and table batch updates. Complete cross-display coordinates, Core Animation, custom presentation and some editing interactions remain incomplete.
- **Graphics:** Metal-to-Vulkan graphics and compute commands, resource synchronization, submission batching, scene presentation and selected MSAA resolves. AIR translation, partial workgroups and some depth/stencil combinations remain limited.
- **Media and devices:** Audio decoding, pixel buffers, H.264 writing, photo access and selected device services. Real-time AudioQueue, full audio mixing, background recording and some location capabilities remain unimplemented.
- **Networking and security:** HTTP tasks and caching, TLS, RSA/EC, revocation policies, shared containers and keychain. Background restoration, authentication and storage semantics remain subject to host platform limitations.

iOS-specific accounts, payments, push notifications and platform identifiers require corresponding host services. Compatibility evolves with the implementation and must be verified for each application version.

## License and attribution

This project is licensed under [PolyForm Noncommercial 1.0.0](LICENSE).

**This repository is intended for learning, research, and noncommercial development. Commercial use and use for profit are not permitted.** The license allows noncommercial use, modification, redistribution, and reuse of code. See `LICENSE` for the full terms.

Source repository: [ThatSkyOldServer/IOS2Android](https://github.com/ThatSkyOldServer/IOS2Android). Code reused from this project must credit the original authors or link to the source repository.

## Redistribution

- You may copy, modify, and redistribute the project for noncommercial purposes, including source code, compiled binaries, and modified versions.
- Every redistribution must include the `LICENSE` text or its official URL and preserve every line beginning with `Required Notice:` in [NOTICE](NOTICE), including the authors and source repository URL.
- Redistribution and subsequent use remain subject to the noncommercial terms. The project and modified versions may not be used commercially or for profit, and project code may not be republished under a license that permits commercial use.
- Third-party tools, libraries, and SDKs retain their own licenses and attribution requirements. This license does not authorize redistribution of the original iOS applications, their assets, or third-party dependencies. Distributing them requires separate permission or compliance with their applicable licenses.

The runtime LZFSE decoder comes from Apple under its [BSD-3-Clause license](third_party/lzfse/LICENSE). The license text is also included in generated APKs.

See `LICENSE` for the complete and governing terms.
