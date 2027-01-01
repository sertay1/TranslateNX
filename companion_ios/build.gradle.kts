plugins {
    kotlin("multiplatform") version "2.3.20"
}

kotlin {
    jvm()  // yalnızca testler: köprü mantığı Mac olmadan da denenebilsin
    macosArm64()
    listOf(iosArm64(), iosSimulatorArm64()).forEach {
        it.binaries.framework {
            baseName = "Bridge"
            isStatic = true
        }
    }
    applyDefaultHierarchyTemplate()

    sourceSets {
        commonMain.dependencies {
            implementation("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.10.2")
            implementation("org.jetbrains.kotlinx:kotlinx-serialization-json:1.10.0")
            implementation("org.jetbrains.kotlinx:atomicfu:0.32.1")
            implementation("io.ktor:ktor-network:3.4.5")
        }
        commonTest.dependencies { implementation(kotlin("test")) }
    }
}
