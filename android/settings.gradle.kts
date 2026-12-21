pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "CardboardRacingVR"

include(":app", ":tracking", ":protocol", ":cardboard")
// El protocolo vive junto a su especificación y a la implementación C++.
project(":protocol").projectDir = file("../shared/protocols/kotlin")
