#ifndef EXECUTE_FILE_PICKER_WIRE_H
#define EXECUTE_FILE_PICKER_WIRE_H

/* Private AMD64 GUI request; no capability is installed by this capsule.
 * mode is supplied separately as GuiRequest's integer argument. */
#define EXECUTE_GUI_FILE_DIALOG_PICK 85
#define EXECUTE_FILE_PICKER_MAX_FILTERS 32
#define EXECUTE_FILE_PICKER_MAX_TEXT 1024

enum execute_file_picker_mode { EXECUTE_PICK_OPEN, EXECUTE_PICK_SAVE };
enum execute_file_picker_flags {
    EXECUTE_PICK_OVERWRITE_CONFIRMED = 1,
    EXECUTE_PICK_WRITABLE = 2,
};

struct execute_file_picker_exchange {
    DWORD options, filter_count, filter_index, result_capacity;
    LPCWSTR folder, filename, title, default_extension, ok_label, filename_label;
    const COMDLG_FILTERSPEC *filters;
    LPWSTR result;
    DWORD result_flags;
};

C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, folder) == 16);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, filters) == 64);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, result) == 72);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, result_flags) == 80);
#endif
