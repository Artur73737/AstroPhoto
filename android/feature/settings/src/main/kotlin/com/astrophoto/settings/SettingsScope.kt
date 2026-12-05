package com.astrophoto.settings

enum class SettingsScope(val title: String, val primaryKeys: Set<String>, val cameraControls: Boolean = false) {
    General("General settings", setOf("output_directory", "session_name", "save_destination", "camera_module", "language", "light_theme", "night_theme")),
    Photo("Photo settings", setOf("single_capture"), true),
    Sequence("Sequence settings", setOf("sequence"), true),
    Focus("Focus settings", emptySet(), true),
    CaptureArea("Capture settings", setOf("zwo_capture"), true),
    Stack("Stack settings", emptySet(), true),
}
