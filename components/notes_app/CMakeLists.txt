# Notes: dictation tidied by Swifty, kept as Markdown in Swifty's folder on the NAS.
idf_component_register(
    SRCS "src/notes_app.cpp" "src/notes_ui.cpp" "src/notes_model.cpp"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES lvgl
    PRIV_REQUIRES mosaico_ui swifty_app files_app mosaico_storage board_mic iris_ext esp_iris log bblanchon__arduinojson)
