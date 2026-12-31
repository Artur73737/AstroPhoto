plugins { id("com.android.library"); id("org.jetbrains.kotlin.android"); id("org.jetbrains.kotlin.plugin.compose") }
android {
    namespace = "com.astrophoto.controller"; compileSdk = 35
    val arrowSvg = rootProject.file("../assets/telescope/mount-arrow.svg").readText()
    val points = arrowSvg.substringAfter("points=\"").substringBefore('"')
    defaultConfig {
        minSdk = 26
        resValue("string", "mount_arrow_path", "M $points Z")
    }
    buildFeatures { compose = true }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    kotlinOptions { jvmTarget = "17" }
    testOptions { unitTests.isIncludeAndroidResources = true }
}
dependencies {
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.robolectric:robolectric:4.14.1")
    testImplementation("androidx.compose.ui:ui-test-junit4")
    debugImplementation("androidx.compose.ui:ui-test-manifest")
    implementation(project(":feature:zwocapture"))
    implementation(project(":feature:livestack"))
    implementation(project(":feature:connection"))
    implementation(project(":feature:liveview"))
    api(platform("androidx.compose:compose-bom:2024.12.01"))
    api("androidx.compose.material3:material3")
    api("androidx.compose.ui:ui")
    api("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material:material-icons-extended")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation(project(":core:network")); implementation(project(":core:designsystem")); implementation(project(":feature:settings")); implementation(project(":feature:gallery"))
}
