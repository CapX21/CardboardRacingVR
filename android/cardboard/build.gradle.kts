// Geometría del visor (parámetros tipo Cardboard, distorsión de lentes, malla y reproyección). Kotlin puro: se
// prueba en la JVM. El render OpenGL ES que la usa vive en :app.
plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "com.cardboardracing.vr.cardboard"
    compileSdk = 37

    defaultConfig {
        minSdk = 30
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    testImplementation(libs.junit)
}
