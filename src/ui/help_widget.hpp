#pragma once

namespace rb::ui {

// Renders a clickable & hoverable "(?)" help button backed by GetTelemetryChartGlossary().
// Hovering previews the summary; clicking opens a full scrollable educational guide popup.
void RenderSectionHelpButton(const char* glossaryKey, bool sameLine = true);

} // namespace rb::ui
