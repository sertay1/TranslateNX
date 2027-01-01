plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.compose.compiler)
}

android {
    namespace = "com.sertay.translatenxbridge"
    compileSdk {
    version = release(37) { minorApiLevel = 1 }
  }

    defaultConfig {
        applicationId = "com.sertay.translatenxbridge"
        minSdk = 26
        targetSdk = 36
        versionCode = 250
        versionName = "2.5.0"
        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a")
        }
    }

    buildTypes {
        release {
            // Önceki sürümlerle aynı imza: APK, kurulu uygulamanın üstüne kurulabilsin
            signingConfig = signingConfigs.getByName("debug")
            isMinifyEnabled = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
        aidl = false
        buildConfig = false
        shaders = false
    }

    packaging {
        resources {
            excludes += "/META-INF/{AL2.0,LGPL2.1}"
        }
    }
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    val composeBom = platform(libs.androidx.compose.bom)
    implementation(composeBom)

    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.activity.compose)

    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.material3)
    implementation("androidx.compose.material:material-icons-core")
    debugImplementation(libs.androidx.compose.ui.tooling)

    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.10.2")

    // Google ML Kit On-Device OCR (Latin + Japanese + Chinese + Korean)
    implementation("com.google.mlkit:text-recognition:16.0.1")
    implementation("com.google.mlkit:text-recognition-japanese:16.0.1")
    implementation("com.google.mlkit:text-recognition-chinese:16.0.1")
    implementation("com.google.mlkit:text-recognition-korean:16.0.1")

    // Google ML Kit On-Device Offline Translation
    implementation("com.google.mlkit:translate:17.0.3")

    testImplementation(libs.junit)
    // Android'in birim test kopyasında org.json boştur; gerçek kitaplık verilirse JSON testleri de çalışır:
    //   gradlew testDebugUnitTest -PorgJsonJar="C:/Program Files/Android/Android Studio/plugins/grazie/lib/org.json-json.jar"
    (findProperty("orgJsonJar") as String?)?.let { testImplementation(files(it)) }
}
