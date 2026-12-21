plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "com.cardboardracing.vr.protocol"
    compileSdk = 37

    defaultConfig {
        minSdk = 30
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    // Vectores normativos compartidos con las pruebas C++ (tests/protocol-vectors).
    val vectorsDir = rootProject.file("../tests/protocol-vectors").absolutePath
    testOptions {
        unitTests.all {
            it.systemProperty("crvr.vectorsDir", vectorsDir)
        }
    }
}

dependencies {
    testImplementation(libs.junit)
}
