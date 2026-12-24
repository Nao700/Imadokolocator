import java.util.Properties

plugins {
    id("com.android.application")
}

val root = rootDir.resolve("../..").normalize()

// The version of the whole project is in the CMakeLists.txt at the top.
val projectVersion = Regex("""project\(\w+ VERSION (\d+)\.(\d+)\.(\d+)""")
    .find(root.resolve("CMakeLists.txt").readText())!!.groupValues.drop(1).map(String::toInt)

// muni.bin, spots.bin and parks.bin, which are not in the repository: see docs/android.md.
val dataDir = (findProperty("imdk.data") as String?)?.let(::file) ?: root.resolve("out")

// The licences, shown by the app.
val noticesDir = projectDir.resolve("build/notices")

// An update installs only over an app with the same signature, so the key has to be kept.
val signing = (findProperty("imdk.signing") as String?)?.let { path ->
    Properties().apply { file(path).inputStream().use(::load) }.also { it["dir"] = file(path).parent }
}

android {
    namespace = "jp.nao700.imadoko"
    compileSdk = 36
    ndkVersion = "28.2.13676358"  // from 28 on, libraries fit phones with memory pages of 16 KB

    defaultConfig {
        applicationId = "jp.nao700.imadoko"
        minSdk = 26
        targetSdk = 36  // from 37 on, the LAN needs a permission: ACCESS_LOCAL_NETWORK
        versionName = projectVersion.joinToString(".")
        versionCode = projectVersion.fold(0) { v, part -> v * 100 + part }
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
        externalNativeBuild { cmake { targets += "imadoko" } }
    }
    externalNativeBuild {
        cmake { path = root.resolve("CMakeLists.txt") }
    }
    sourceSets["main"].assets.directories += dataDir.path
    sourceSets["main"].assets.directories += noticesDir.path
    androidResources { noCompress += "bin" }  // the app maps them into memory

    if (signing != null) {
        signingConfigs.create("release") {
            storeFile = File(signing.getProperty("dir"), signing.getProperty("storeFile"))
            storePassword = signing.getProperty("password")
            keyAlias = signing.getProperty("keyAlias")
            keyPassword = signing.getProperty("password")
        }
        buildTypes["release"].signingConfig = signingConfigs["release"]
    }
    lint {
        disable += listOf("HardcodedText", "SetTextI18n")  // the app is in Japanese only
        disable += listOf("OldTargetApi", "GradleDependency", "MonochromeLauncherIcon", "DataExtractionRules")
        disable += "WakelockTimeout"  // held for as long as the notification is there
        disable += "UnnecessaryRequiredFeature"
    }
}

dependencies {
    testImplementation("junit:junit:4.13.2")
}

// The tests use the core built for this PC: cmake -B build -DIMDK_JNI=ON
tasks.withType<Test> {
    val library = root.resolve("build/apps/android/app/src/main/cpp")
    systemProperty("java.library.path", library.path)
    systemProperty("imdk.root", root.path)
    inputs.dir(library)
}

tasks.register("checkData") {
    val missing = listOf("muni.bin", "spots.bin", "parks.bin").filter { !dataDir.resolve(it).isFile }
    val dir = dataDir.path
    doLast { if (missing.isNotEmpty()) throw GradleException("$missing not found in $dir: see docs/android.md") }
}
tasks.register<Copy>("copyNotices") {
    from(root.resolve("THIRD_PARTY_NOTICES.md")) { rename { "notices.txt" } }
    into(noticesDir)
}
tasks.named("preBuild") { dependsOn("checkData", "copyNotices") }
