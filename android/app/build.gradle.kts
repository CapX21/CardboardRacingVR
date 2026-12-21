plugins {
    alias(libs.plugins.android.application)
}

android {
    namespace = "com.cardboardracing.vr"
    compileSdk = 37

    defaultConfig {
        applicationId = "com.cardboardracing.vr"
        minSdk = 30 // Android 11: MediaFormat.KEY_LOW_LATENCY (Fase 3)
        targetSdk = 36 // Galaxy S24 con Android 16
        versionCode = 2
        versionName = "0.2.0"
    }
    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures {
        buildConfig = true
    }
    packaging {
        jniLibs {
            // El NPU carga su biblioteca desde un archivo suelto: no puede leerla dentro del APK.
            useLegacyPackaging = true
            // Solo el NPU Hexagon V75 (Snapdragon 8 Gen 3, Galaxy S24).
            excludes += listOf("**/libQnnGpu.so", "**/libQnnDsp*.so", "**/libQnnHtpV68*.so", "**/libQnnHtpV69*.so",
                "**/libQnnHtpV73*.so", "**/libQnnHtpV79*.so", "**/libQnnHtpV81*.so")
            // El compilador del NPU (84 MB) solo hace falta para regenerar assets/depth: gradlew assembleDebug -PdepthCompile
            if (!providers.gradleProperty("depthCompile").isPresent) excludes += "**/libQnnHtpPrepare.so"
        }
    }
}

dependencies {
    implementation(project(":protocol"))
    implementation(project(":tracking"))
    implementation(project(":cardboard"))
    implementation(libs.arcore) // modo realidad aumentada (cámara + seguimiento 6DoF)
    implementation(libs.onnxruntime.qnn) // profundidad del fondo de RA en el NPU (DepthNet)
    testImplementation(libs.junit)
}
