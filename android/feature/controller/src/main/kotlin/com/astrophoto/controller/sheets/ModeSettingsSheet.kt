package com.astrophoto.controller.sheets

import com.astrophoto.designsystem.HeaderSheet
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp

@Composable internal fun ModeSettingsSheet(title: String, dismiss: () -> Unit, content: @Composable ColumnScope.() -> Unit) {
    HeaderSheet(title, dismiss) {
        Column(Modifier.fillMaxWidth().fillMaxHeight(.76f).verticalScroll(rememberScrollState()).padding(vertical = 12.dp), verticalArrangement = Arrangement.spacedBy(10.dp), content = content)
    }
}
