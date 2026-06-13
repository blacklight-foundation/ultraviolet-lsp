plugins {
    id("org.jetbrains.intellij.platform")
    kotlin("jvm") version "2.2.21"
}

group = "foundation.blacklight"
version = "0.1.0"

dependencies {
    intellijPlatform {
        intellijIdea("2026.1.3")
    }
}

kotlin {
    jvmToolchain(21)
}

intellijPlatform {
    pluginConfiguration {
        ideaVersion {
            sinceBuild = "252.25557"
        }
    }
}
