# android/

Phone side. Kotlin, Gradle, OpenGL ES, MediaCodec, ARCore. minSdk 30.

| Module | What it does |
|---|---|
| `app/` | Activity, connection, video decoding, headset renderer, AR cameras, on-device depth |
| `tracking/` | Sensors, orientation fusion, recentering, pose history |
| `cardboard/` | Pure math with unit tests: lens distortion, reprojection, AR alignment, stereo matching |
| `:protocol` | Wire format, in `shared/protocols/kotlin` |
