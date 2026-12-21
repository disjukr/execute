#ifndef EXECUTE_FILE_PICKER_WIRE_H
#define EXECUTE_FILE_PICKER_WIRE_H

/* GUI_FILE_DIALOG_PICK in process-services.h takes a mode and an AMD64
 * exchange. Mode 2 with no exchange queries the launch capability. */
#define EXECUTE_FILE_PICKER_MAX_FILTERS 32
#define EXECUTE_FILE_PICKER_MAX_TEXT 1024

enum execute_file_picker_mode { EXECUTE_PICK_OPEN, EXECUTE_PICK_SAVE, EXECUTE_PICK_QUERY, EXECUTE_PICK_BROWSE,
    EXECUTE_DIALOG_OPEN, EXECUTE_DIALOG_SAVE };
enum execute_file_picker_flags {
    EXECUTE_PICK_OVERWRITE_CONFIRMED = 1,
    EXECUTE_PICK_WRITABLE = 2,
};

struct execute_file_picker_exchange {
    /* filter_index is in/out. For Explorer multiselect, result_capacity
     * returns the UTF-16 count including both terminating nulls. */
    DWORD options, filter_count, filter_index, result_capacity;
    LPCWSTR folder, filename, title, default_extension, ok_label, filename_label;
    const COMDLG_FILTERSPEC *filters;
    LPWSTR result;
    DWORD result_flags;
};

/* SHBrowseForFolder distinguishes an initial selection from the root of
 * the allowed subtree. Older file-dialog capsules use the prefix only. */
struct execute_folder_picker_exchange {
    struct execute_file_picker_exchange picker;
    LPCWSTR root;
};

/* Extended COM exchange. The guest can request an exact-sized result
 * buffer after the user has made a selection, bypassing OPENFILENAME. */
enum execute_dialog_action {
    EXECUTE_DIALOG_SHOW, EXECUTE_DIALOG_RESIZE, EXECUTE_DIALOG_SUBSCRIBE,
    EXECUTE_DIALOG_DEFAULT, EXECUTE_DIALOG_ACCEPT, EXECUTE_DIALOG_REFUSE, EXECUTE_DIALOG_CLOSE,
};
enum execute_dialog_event {
    EXECUTE_DIALOG_DONE, EXECUTE_DIALOG_TYPE, EXECUTE_DIALOG_CHANGING, EXECUTE_DIALOG_FOLDER,
    EXECUTE_DIALOG_SELECTION, EXECUTE_DIALOG_OVERWRITE, EXECUTE_DIALOG_OK,
};
struct execute_dialog_exchange {
    struct execute_file_picker_exchange picker;
    DWORD action;
    DWORD event;
};
C_ASSERT(FIELD_OFFSET(struct execute_dialog_exchange, action) == 88);

C_ASSERT(FIELD_OFFSET(struct execute_folder_picker_exchange, root) == 88);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, folder) == 16);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, filters) == 64);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, result) == 72);
C_ASSERT(FIELD_OFFSET(struct execute_file_picker_exchange, result_flags) == 80);
#endif
