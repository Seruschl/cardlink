import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// Optional release key: android/keystore.properties (never commit it!) with
//   storeFile=/path/to/release.jks
//   storePassword=...
//   keyAlias=cardlink
//   keyPassword=...
// Without that file the release APK is signed with the local debug key (fine for sideloading).
// The file can also be passed explicitly: ./gradlew assembleRelease -PcardlinkKeystore=/path/to/file.properties
val keystoreProps = Properties().apply {
    val custom = project.findProperty("cardlinkKeystore") as String?
    val f = if (custom != null) file(custom) else rootProject.file("keystore.properties")
    if (f.exists()) f.inputStream().use { load(it) }
}

android {
    namespace = "io.cardlink.companion"
    compileSdk = 35

    defaultConfig {
        applicationId = "io.cardlink.companion"
        minSdk = 29
        targetSdk = 35
        versionCode = 3
        versionName = "1.2.0"
    }

    signingConfigs {
        if (!keystoreProps.isEmpty) {
            create("release") {
                storeFile = file(keystoreProps.getProperty("storeFile"))
                storePassword = keystoreProps.getProperty("storePassword")
                keyAlias = keystoreProps.getProperty("keyAlias")
                keyPassword = keystoreProps.getProperty("keyPassword")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            // Updates must be signed with the same key as the installed app.
            signingConfig = if (keystoreProps.isEmpty) signingConfigs.getByName("debug")
                            else signingConfigs.getByName("release")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
}
