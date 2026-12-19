// mydock-control: Native GTK4 settings app for mydock on Linux.
// Edits Config::Path() immediately on every change and notifies the running
// mydock instance via IpcClientSend("reload").

#include "core/Config.hpp"
#include "core/Version.hpp"
#include "platform/IpcServer.hpp"

#include <gtk/gtk.h>

#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

using namespace mydock::linux_app;

namespace {

struct ControlApp {
    GtkApplication* app = nullptr;
    GtkWidget* window = nullptr;
    GtkWidget* statusLabel = nullptr;
    GtkWidget* slideListBox = nullptr;
    GtkWidget* folderListBox = nullptr;
    Config cfg;

    void SaveAndReload(const char* note = "Saved & reloaded") {
        const bool saved = cfg.Save();
        std::string reply;
        const bool sent = saved && IpcClientSend("reload", &reply, 250);
        if (statusLabel) {
            if (!saved) {
                gtk_label_set_text(GTK_LABEL(statusLabel), "Failed to save config.json");
            } else if (sent) {
                gtk_label_set_text(GTK_LABEL(statusLabel), note);
            } else {
                gtk_label_set_text(GTK_LABEL(statusLabel), "Saved (mydock not running)");
            }
        }
    }
};

std::string JoinLines(const std::vector<std::string>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out.push_back('\n');
        out += items[i];
    }
    return out;
}

std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        if (s < line.size()) out.push_back(line.substr(s));
    }
    return out;
}

std::string SlideDisplayName(const std::string& id) {
    if (id == "clipboard") return "Files & Clipboard";
    if (id == "music") return "Music";
    if (id == "clock") return "Clock & Focus";
    if (id == "controls") return "Control Center";
    return id;
}

void ApplyControlCss() {
    static const char* kCss =
        "window.mydock-control {"
        "  background-color: #0b0b0c;"
        "  color: #f4f4f6;"
        "}"
        "stacksidebar {"
        "  background-color: #0f0f10;"
        "  border-right: 1px solid #242426;"
        "  padding: 8px;"
        "}"
        "stacksidebar row {"
        "  border-radius: 10px;"
        "  padding: 8px 14px;"
        "  margin: 2px 0;"
        "  color: #b4b4ba;"
        "}"
        "stacksidebar row:selected {"
        "  background-color: #222226;"
        "  color: #f8f8fa;"
        "}"
        ".card {"
        "  background-color: #161618;"
        "  border: 1px solid #242426;"
        "  border-radius: 14px;"
        "  padding: 12px 16px;"
        "}"
        ".page-title {"
        "  font-size: 22px;"
        "  font-weight: 700;"
        "  color: #f8f8fa;"
        "}"
        ".section-label {"
        "  font-size: 11px;"
        "  font-weight: 600;"
        "  color: #84848c;"
        "}"
        ".row-title {"
        "  font-size: 13px;"
        "  font-weight: 600;"
        "  color: #f2f2f5;"
        "}"
        ".row-desc {"
        "  font-size: 11px;"
        "  color: #8d8d96;"
        "}"
        "entry, spinbutton, textview text {"
        "  background-color: #0e0e10;"
        "  color: #f4f4f6;"
        "  border: 1px solid #2e2e32;"
        "  border-radius: 8px;"
        "}"
        "button {"
        "  background-color: #222226;"
        "  color: #f4f4f6;"
        "  border: 1px solid #323236;"
        "  border-radius: 8px;"
        "  padding: 5px 12px;"
        "}"
        "button:hover {"
        "  background-color: #2c2c32;"
        "}"
        "button.primary-btn {"
        "  background-color: #f2f2f5;"
        "  color: #0c0c0e;"
        "  font-weight: 600;"
        "}";

    GtkCssProvider* provider = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, kCss);
#else
    gtk_css_provider_load_from_data(provider, kCss, -1);
#endif
    if (GdkDisplay* disp = gdk_display_get_default()) {
        gtk_style_context_add_provider_for_display(
            disp, GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_unref(provider);
}

GtkWidget* MakePageBox(const char* title, const char* subtitle = nullptr) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(box, 24);
    gtk_widget_set_margin_bottom(box, 24);
    gtk_widget_set_margin_start(box, 28);
    gtk_widget_set_margin_end(box, 28);

    GtkWidget* lbl = gtk_label_new(title);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_widget_add_css_class(lbl, "page-title");
    gtk_box_append(GTK_BOX(box), lbl);

    if (subtitle) {
        GtkWidget* sub = gtk_label_new(subtitle);
        gtk_widget_set_halign(sub, GTK_ALIGN_START);
        gtk_label_set_wrap(GTK_LABEL(sub), TRUE);
        gtk_widget_add_css_class(sub, "row-desc");
        gtk_box_append(GTK_BOX(box), sub);
    }
    return box;
}

GtkWidget* WrapScrolled(GtkWidget* content) {
    GtkWidget* sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), content);
    return sw;
}

GtkWidget* MakeCard(GtkWidget* parent, const char* sectionTitle = nullptr) {
    if (sectionTitle) {
        GtkWidget* sec = gtk_label_new(sectionTitle);
        gtk_widget_set_halign(sec, GTK_ALIGN_START);
        gtk_widget_add_css_class(sec, "section-label");
        gtk_box_append(GTK_BOX(parent), sec);
    }
    GtkWidget* card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(card, "card");
    gtk_box_append(GTK_BOX(parent), card);
    return card;
}

GtkWidget* MakeRow(GtkWidget* card, const char* title, const char* desc, GtkWidget* control) {
    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    GtkWidget* textCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(textCol, TRUE);
    GtkWidget* t = gtk_label_new(title);
    gtk_widget_set_halign(t, GTK_ALIGN_START);
    gtk_widget_add_css_class(t, "row-title");
    gtk_box_append(GTK_BOX(textCol), t);
    if (desc && desc[0] != '\0') {
        GtkWidget* d = gtk_label_new(desc);
        gtk_widget_set_halign(d, GTK_ALIGN_START);
        gtk_label_set_wrap(GTK_LABEL(d), TRUE);
        gtk_widget_add_css_class(d, "row-desc");
        gtk_box_append(GTK_BOX(textCol), d);
    }
    gtk_box_append(GTK_BOX(row), textCol);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), control);
    gtk_box_append(GTK_BOX(card), row);
    return row;
}

struct BoolBind {
    ControlApp* ui;
    bool* field;
};

struct IntBind {
    ControlApp* ui;
    int* field;
};

struct StrBind {
    ControlApp* ui;
    std::string* field;
};

struct SlideAction {
    ControlApp* ui;
    size_t index;
    int delta;  // -1 up, +1 down, 0 toggle
};

struct FolderRemove {
    ControlApp* ui;
    size_t index;
};

void AddSwitchRow(ControlApp* ui, GtkWidget* card, const char* title, const char* desc, bool* field) {
    GtkWidget* sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), *field ? TRUE : FALSE);
    auto* bind = new BoolBind{ui, field};
    g_signal_connect_data(
        sw, "state-set",
        G_CALLBACK(+[](GtkSwitch*, gboolean state, gpointer data) -> gboolean {
            auto* b = static_cast<BoolBind*>(data);
            *b->field = (state != FALSE);
            b->ui->SaveAndReload();
            return FALSE;
        }),
        bind,
        +[](gpointer data, GClosure*) { delete static_cast<BoolBind*>(data); },
        static_cast<GConnectFlags>(0));
    MakeRow(card, title, desc, sw);
}

void AddSpinRow(ControlApp* ui,
                GtkWidget* card,
                const char* title,
                const char* desc,
                int* field,
                double minV,
                double maxV,
                double step) {
    GtkWidget* spin = gtk_spin_button_new_with_range(minV, maxV, step);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), static_cast<double>(*field));
    auto* bind = new IntBind{ui, field};
    g_signal_connect_data(
        spin, "value-changed",
        G_CALLBACK(+[](GtkSpinButton* s, gpointer data) {
            auto* b = static_cast<IntBind*>(data);
            *b->field = gtk_spin_button_get_value_as_int(s);
            b->ui->SaveAndReload();
        }),
        bind,
        +[](gpointer data, GClosure*) { delete static_cast<IntBind*>(data); },
        static_cast<GConnectFlags>(0));
    MakeRow(card, title, desc, spin);
}

void AddEntryRow(ControlApp* ui, GtkWidget* card, const char* title, const char* desc, std::string* field) {
    GtkWidget* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), field->c_str());
    gtk_widget_set_size_request(entry, 210, -1);
    auto* bind = new StrBind{ui, field};
    g_signal_connect_data(
        entry, "changed",
        G_CALLBACK(+[](GtkEditable* ed, gpointer data) {
            auto* b = static_cast<StrBind*>(data);
            *b->field = gtk_editable_get_text(ed);
            b->ui->SaveAndReload();
        }),
        bind,
        +[](gpointer data, GClosure*) { delete static_cast<StrBind*>(data); },
        static_cast<GConnectFlags>(0));
    MakeRow(card, title, desc, entry);
}

void AddTextListCard(ControlApp* ui,
                     GtkWidget* parent,
                     const char* section,
                     const char* desc,
                     std::vector<std::string>* field) {
    GtkWidget* card = MakeCard(parent, section);
    if (desc) {
        GtkWidget* d = gtk_label_new(desc);
        gtk_widget_set_halign(d, GTK_ALIGN_START);
        gtk_label_set_wrap(GTK_LABEL(d), TRUE);
        gtk_widget_add_css_class(d, "row-desc");
        gtk_box_append(GTK_BOX(card), d);
    }
    GtkWidget* tv = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_widget_set_size_request(tv, -1, 86);
    GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    const std::string joined = JoinLines(*field);
    gtk_text_buffer_set_text(buf, joined.c_str(), -1);

    GtkWidget* saveBtn = gtk_button_new_with_label("Apply");
    gtk_widget_set_halign(saveBtn, GTK_ALIGN_END);
    struct TextSaveBind {
        ControlApp* ui;
        std::vector<std::string>* field;
        GtkTextBuffer* buf;
    };
    auto* bind = new TextSaveBind{ui, field, buf};
    g_signal_connect_data(
        saveBtn, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            auto* b = static_cast<TextSaveBind*>(data);
            GtkTextIter start, end;
            gtk_text_buffer_get_bounds(b->buf, &start, &end);
            gchar* txt = gtk_text_buffer_get_text(b->buf, &start, &end, FALSE);
            *b->field = SplitLines(txt ? txt : "");
            g_free(txt);
            b->ui->SaveAndReload("List updated");
        }),
        bind,
        +[](gpointer data, GClosure*) { delete static_cast<TextSaveBind*>(data); },
        static_cast<GConnectFlags>(0));

    gtk_box_append(GTK_BOX(card), tv);
    gtk_box_append(GTK_BOX(card), saveBtn);
}

void ClearBox(GtkWidget* box) {
    while (GtkWidget* child = gtk_widget_get_first_child(box)) {
        gtk_box_remove(GTK_BOX(box), child);
    }
}

void RebuildSlidesList(ControlApp* ui) {
    ClearBox(ui->slideListBox);
    for (size_t i = 0; i < ui->cfg.slides.size(); ++i) {
        auto& entry = ui->cfg.slides[i];
        GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

        GtkWidget* lbl = gtk_label_new(SlideDisplayName(entry.id).c_str());
        gtk_widget_set_halign(lbl, GTK_ALIGN_START);
        gtk_widget_set_hexpand(lbl, TRUE);
        gtk_widget_add_css_class(lbl, "row-title");
        gtk_box_append(GTK_BOX(row), lbl);

        GtkWidget* up = gtk_button_new_with_label("↑");
        gtk_widget_set_sensitive(up, i > 0 ? TRUE : FALSE);
        auto* upBind = new SlideAction{ui, i, -1};
        g_signal_connect_data(
            up, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer data) {
                auto* a = static_cast<SlideAction*>(data);
                if (a->index > 0 && a->index < a->ui->cfg.slides.size()) {
                    std::swap(a->ui->cfg.slides[a->index], a->ui->cfg.slides[a->index - 1]);
                    a->ui->SaveAndReload();
                    RebuildSlidesList(a->ui);
                }
            }),
            upBind, +[](gpointer d, GClosure*) { delete static_cast<SlideAction*>(d); },
            static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(row), up);

        GtkWidget* down = gtk_button_new_with_label("↓");
        gtk_widget_set_sensitive(down, (i + 1 < ui->cfg.slides.size()) ? TRUE : FALSE);
        auto* downBind = new SlideAction{ui, i, 1};
        g_signal_connect_data(
            down, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer data) {
                auto* a = static_cast<SlideAction*>(data);
                if (a->index + 1 < a->ui->cfg.slides.size()) {
                    std::swap(a->ui->cfg.slides[a->index], a->ui->cfg.slides[a->index + 1]);
                    a->ui->SaveAndReload();
                    RebuildSlidesList(a->ui);
                }
            }),
            downBind, +[](gpointer d, GClosure*) { delete static_cast<SlideAction*>(d); },
            static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(row), down);

        GtkWidget* sw = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(sw), entry.enabled ? TRUE : FALSE);
        auto* tBind = new SlideAction{ui, i, 0};
        g_signal_connect_data(
            sw, "state-set",
            G_CALLBACK(+[](GtkSwitch*, gboolean state, gpointer data) -> gboolean {
                auto* a = static_cast<SlideAction*>(data);
                if (a->index < a->ui->cfg.slides.size()) {
                    a->ui->cfg.slides[a->index].enabled = (state != FALSE);
                    a->ui->SaveAndReload();
                }
                return FALSE;
            }),
            tBind, +[](gpointer d, GClosure*) { delete static_cast<SlideAction*>(d); },
            static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(row), sw);

        gtk_box_append(GTK_BOX(ui->slideListBox), row);
    }
}

void RebuildFoldersList(ControlApp* ui) {
    ClearBox(ui->folderListBox);
    if (ui->cfg.searchFolders.empty()) {
        GtkWidget* empty = gtk_label_new("Using default XDG user directories");
        gtk_widget_set_halign(empty, GTK_ALIGN_START);
        gtk_widget_add_css_class(empty, "row-desc");
        gtk_box_append(GTK_BOX(ui->folderListBox), empty);
        return;
    }
    for (size_t i = 0; i < ui->cfg.searchFolders.size(); ++i) {
        GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget* lbl = gtk_label_new(ui->cfg.searchFolders[i].c_str());
        gtk_widget_set_halign(lbl, GTK_ALIGN_START);
        gtk_widget_set_hexpand(lbl, TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_MIDDLE);
        gtk_box_append(GTK_BOX(row), lbl);

        GtkWidget* rm = gtk_button_new_with_label("Remove");
        auto* b = new FolderRemove{ui, i};
        g_signal_connect_data(
            rm, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer data) {
                auto* r = static_cast<FolderRemove*>(data);
                if (r->index < r->ui->cfg.searchFolders.size()) {
                    r->ui->cfg.searchFolders.erase(r->ui->cfg.searchFolders.begin() + static_cast<long>(r->index));
                    r->ui->SaveAndReload();
                    RebuildFoldersList(r->ui);
                }
            }),
            b, +[](gpointer d, GClosure*) { delete static_cast<FolderRemove*>(d); },
            static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(row), rm);
        gtk_box_append(GTK_BOX(ui->folderListBox), row);
    }
}

void AddSearchFolderPath(ControlApp* ui, const char* path) {
    if (!path || path[0] == '\0') return;
    std::string p(path);
    if (std::find(ui->cfg.searchFolders.begin(), ui->cfg.searchFolders.end(), p) == ui->cfg.searchFolders.end()) {
        ui->cfg.searchFolders.push_back(std::move(p));
        ui->SaveAndReload("Folder added");
        RebuildFoldersList(ui);
    }
}

void OnAddFolderClicked(GtkButton*, gpointer userData) {
    auto* ui = static_cast<ControlApp*>(userData);
#if GTK_CHECK_VERSION(4, 10, 0)
    GtkFileDialog* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Choose a folder to search");
    gtk_file_dialog_select_folder(
        dialog, GTK_WINDOW(ui->window), nullptr,
        +[](GObject* source, GAsyncResult* res, gpointer data) {
            auto* self = static_cast<ControlApp*>(data);
            GError* err = nullptr;
            GFile* folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source), res, &err);
            if (err) {
                g_error_free(err);
                return;
            }
            if (folder) {
                if (gchar* path = g_file_get_path(folder)) {
                    AddSearchFolderPath(self, path);
                    g_free(path);
                }
                g_object_unref(folder);
            }
        },
        ui);
    g_object_unref(dialog);
#else
    GtkWidget* dialog = gtk_file_chooser_dialog_new(
        "Choose a folder to search",
        GTK_WINDOW(ui->window),
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_Select", GTK_RESPONSE_ACCEPT,
        nullptr);
    g_signal_connect(
        dialog, "response",
        G_CALLBACK(+[](GtkDialog* dlg, int response, gpointer data) {
            auto* self = static_cast<ControlApp*>(data);
            if (response == GTK_RESPONSE_ACCEPT) {
                if (GFile* folder = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dlg))) {
                    if (gchar* path = g_file_get_path(folder)) {
                        AddSearchFolderPath(self, path);
                        g_free(path);
                    }
                    g_object_unref(folder);
                }
            }
            gtk_window_destroy(GTK_WINDOW(dlg));
        }),
        ui);
    gtk_window_present(GTK_WINDOW(dialog));
#endif
}

GtkWidget* BuildHomePage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("mydock Settings", "Changes save instantly and reload the running notch.");
    GtkWidget* card = MakeCard(page, "STATUS");

    std::string verText = "mydock v" + std::string(kVersion);
    if (!ui->cfg.updateSeen.empty() && IsNewerVersion(ui->cfg.updateSeen)) {
        verText += "  (Update available: " + ui->cfg.updateSeen + ")";
    }
    GtkWidget* verRow = gtk_label_new(verText.c_str());
    gtk_widget_set_halign(verRow, GTK_ALIGN_START);
    gtk_widget_add_css_class(verRow, "row-title");
    gtk_box_append(GTK_BOX(card), verRow);

    GtkWidget* pathRow = gtk_label_new(("Config file: " + Config::Path()).c_str());
    gtk_widget_set_halign(pathRow, GTK_ALIGN_START);
    gtk_widget_add_css_class(pathRow, "row-desc");
    gtk_box_append(GTK_BOX(card), pathRow);

    GtkWidget* btnRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    auto makeCmdBtn = [&](const char* label, const char* cmd, bool primary) {
        GtkWidget* btn = gtk_button_new_with_label(label);
        if (primary) gtk_widget_add_css_class(btn, "primary-btn");
        struct CmdBind { ControlApp* ui; const char* cmd; };
        auto* b = new CmdBind{ui, cmd};
        g_signal_connect_data(
            btn, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer data) {
                auto* c = static_cast<CmdBind*>(data);
                std::string reply;
                const bool ok = IpcClientSend(c->cmd, &reply, 400);
                if (c->ui->statusLabel) {
                    gtk_label_set_text(GTK_LABEL(c->ui->statusLabel),
                                       ok ? "Command sent to mydock" : "mydock is not currently running");
                }
            }),
            b, +[](gpointer d, GClosure*) { delete static_cast<CmdBind*>(d); },
            static_cast<GConnectFlags>(0));
        gtk_box_append(GTK_BOX(btnRow), btn);
    };
    makeCmdBtn("Toggle Notch", "toggle", true);
    makeCmdBtn("Open Launcher", "launcher", false);
    makeCmdBtn("Check for Updates", "check-update", false);
    gtk_box_append(GTK_BOX(card), btnRow);

    GtkWidget* updCard = MakeCard(page, "UPDATES");
    AddSwitchRow(ui, updCard, "Check for updates weekly",
                 "Notifies when a newer GitHub release is published.", &ui->cfg.updateCheck);
    GtkWidget* openRel = gtk_button_new_with_label("Open Releases Page");
    g_signal_connect(
        openRel, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer) {
            g_app_info_launch_default_for_uri(kReleasesUrl, nullptr, nullptr);
        }),
        nullptr);
    MakeRow(updCard, "Releases", kReleasesUrl, openRel);

    return WrapScrolled(page);
}

GtkWidget* BuildGeneralPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("General");
    GtkWidget* card = MakeCard(page, "BEHAVIOR");
    AddSwitchRow(ui, card, "Expand on hover", "Automatically open the notch when hovering over the pill.",
                 &ui->cfg.expandOnHover);
    AddSpinRow(ui, card, "Hover delay (ms)", "Wait time before hover expansion triggers (100–500 ms).",
               &ui->cfg.hoverDelayMs, 100, 500, 25);
    AddSwitchRow(ui, card, "Show idle clock", "Display current time on the collapsed pill.", &ui->cfg.idleClock);
    AddSwitchRow(ui, card, "24-hour clock", "Use 24-hour format instead of AM/PM.", &ui->cfg.clock24h);
    AddSwitchRow(ui, card, "UI sounds", "Play subtle audio cues for timer alerts.", &ui->cfg.uiSounds);
    AddSwitchRow(ui, card, "Tray icon", "Keep a desktop status icon available when supported.", &ui->cfg.trayIcon);

    GtkWidget* appCard = MakeCard(page, "APPEARANCE & PLACEMENT");
    const char* themes[] = {"Matte Black", "Album Tint", nullptr};
    GtkWidget* themeDd = gtk_drop_down_new_from_strings(themes);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(themeDd), ui->cfg.theme == "albumTint" ? 1 : 0);
    g_signal_connect(
        themeDd, "notify::selected",
        G_CALLBACK(+[](GtkDropDown* dd, GParamSpec*, gpointer data) {
            auto* self = static_cast<ControlApp*>(data);
            self->cfg.theme = (gtk_drop_down_get_selected(dd) == 1) ? "albumTint" : "matte";
            self->SaveAndReload();
        }),
        ui);
    MakeRow(appCard, "Theme", "Ambient glow behind the notch adapts to album artwork.", themeDd);
    AddSpinRow(ui, appCard, "Monitor index", "0 = primary display (layer-shell compositors).",
               &ui->cfg.monitorIndex, 0, 8, 1);
    AddSpinRow(ui, appCard, "Horizontal offset (px)", "Positive values shift right of center.",
               &ui->cfg.offsetX, -600, 600, 10);

    return WrapScrolled(page);
}

GtkWidget* BuildSlidesPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("Slides", "Choose which slides appear and their left-to-right order.");
    ui->slideListBox = MakeCard(page, "ACTIVE SLIDES");
    RebuildSlidesList(ui);
    return WrapScrolled(page);
}

GtkWidget* BuildMusicPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("Music & Dock");
    GtkWidget* card = MakeCard(page, "MINIMIZED PILL");
    AddSwitchRow(ui, card, "Show synced lyrics on collapsed pill",
                 "Pulls live lines from LRCLIB while music plays.", &ui->cfg.showLyricsOnMinimizedDock);
    AddSwitchRow(ui, card, "Show timer on collapsed pill",
                 "Displays active countdown or focus progress inside the idle pill.",
                 &ui->cfg.showTimerOnMinimizedDock);
    AddSpinRow(ui, card, "Media stale timeout (min)",
                 "Hide paused media status after this many minutes (0 = never).",
                 &ui->cfg.mediaStaleMin, 0, 180, 5);
    AddSpinRow(ui, card, "Auto-clean shelf after drops",
                 "Remove staged files after this many successful drag-outs (0 = keep).",
                 &ui->cfg.autoCleanAfterDrops, 0, 20, 1);
    return WrapScrolled(page);
}

GtkWidget* BuildNotifPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("Notifications");
    GtkWidget* card = MakeCard(page, "LISTENING & PREVIEW");
    AddSwitchRow(ui, card, "Listen to desktop notifications",
                 "Passively monitors org.freedesktop.Notifications via D-Bus BecomeMonitor.",
                 &ui->cfg.notifListen);
    const char* previews[] = {"Sender & message", "Sender only", "Hidden (app name)", nullptr};
    GtkWidget* dd = gtk_drop_down_new_from_strings(previews);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), static_cast<guint>(std::clamp(ui->cfg.notifPreview, 0, 2)));
    g_signal_connect(
        dd, "notify::selected",
        G_CALLBACK(+[](GtkDropDown* w, GParamSpec*, gpointer data) {
            auto* self = static_cast<ControlApp*>(data);
            self->cfg.notifPreview = static_cast<int>(gtk_drop_down_get_selected(w));
            self->SaveAndReload();
        }),
        ui);
    MakeRow(card, "Banner preview", "Controls how much text appears on the collapsed pill.", dd);

    AddTextListCard(ui, page, "RULES", "One per line: app name=mute or app name=bell", &ui->cfg.notifRules);
    return WrapScrolled(page);
}

GtkWidget* BuildLauncherPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("Launcher");
    GtkWidget* folderCard = MakeCard(page, "SEARCH FOLDERS");
    ui->folderListBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(folderCard), ui->folderListBox);
    RebuildFoldersList(ui);

    GtkWidget* addBtn = gtk_button_new_with_label("Add Folder…");
    gtk_widget_set_halign(addBtn, GTK_ALIGN_START);
    g_signal_connect(addBtn, "clicked", G_CALLBACK(&OnAddFolderClicked), ui);
    gtk_box_append(GTK_BOX(folderCard), addBtn);

    AddTextListCard(ui, page, "WEB PREFIXES",
                    "Custom shortcuts, one per line: prefix=https://example.com/?q={q}",
                    &ui->cfg.webPrefixes);
    AddTextListCard(ui, page, "CLIPBOARD EXCLUSIONS",
                    "App names excluded from clipboard history, one per line.",
                    &ui->cfg.clipExcludeExes);
    return WrapScrolled(page);
}

GtkWidget* BuildFocusPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox("Focus & Modes");
    GtkWidget* focusCard = MakeCard(page, "FOCUS TIMER (MINUTES)");
    AddSpinRow(ui, focusCard, "Work session", "Length of each focus round.", &ui->cfg.focusWorkMin, 1, 120, 5);
    AddSpinRow(ui, focusCard, "Short break", "Rest between work rounds.", &ui->cfg.focusBreakMin, 1, 60, 1);
    AddSpinRow(ui, focusCard, "Long break", "Rest after four work rounds.", &ui->cfg.focusLongMin, 5, 90, 5);

    GtkWidget* modeCard = MakeCard(page, "CONTEXT MODES");
    AddSwitchRow(ui, modeCard, "Browser click-through", "Keep minimized pill unobtrusive over browsers.",
                 &ui->cfg.browserClickThrough);
    AddSwitchRow(ui, modeCard, "Game dormant mode", "Hide notch during fullscreen games.",
                 &ui->cfg.gameDormantMode);
    AddTextListCard(ui, page, "BROWSER APPS", "One lowercase executable name per line.", &ui->cfg.browserExes);
    AddTextListCard(ui, page, "GAME APPS", "One lowercase executable name per line.", &ui->cfg.gameExes);
    return WrapScrolled(page);
}

GtkWidget* BuildHotkeysPage(ControlApp* ui) {
    GtkWidget* page = MakePageBox(
        "Hotkeys",
        "On Wayland, bind global shortcuts in your desktop settings to: "
        "mydock --launcher, mydock --clipboard, or mydock --toggle.");
    GtkWidget* card = MakeCard(page, "SHORTCUTS");
    AddEntryRow(ui, card, "Launcher", "Default: Alt+Space", &ui->cfg.launcherHotkey);
    AddEntryRow(ui, card, "Clipboard", "Default: Ctrl+Alt+V", &ui->cfg.clipboardHotkey);
    AddEntryRow(ui, card, "Lyrics toggle", "Default: Ctrl+Alt+L", &ui->cfg.lyricsHotkey);
    AddEntryRow(ui, card, "Mute microphone", "Default: Ctrl+Alt+M", &ui->cfg.micMuteHotkey);
    AddEntryRow(ui, card, "Hide / show notch", "Default: Ctrl+Alt+I", &ui->cfg.hideHotkey);
    return WrapScrolled(page);
}

void OnActivate(GtkApplication* app, gpointer userData) {
    auto* ui = static_cast<ControlApp*>(userData);
    ui->cfg.Load();
    ApplyControlCss();

    ui->window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(ui->window), "mydock Settings");
    gtk_window_set_default_size(GTK_WINDOW(ui->window), 820, 580);
    gtk_widget_add_css_class(ui->window, "mydock-control");

    GtkWidget* outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget* body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand(body, TRUE);

    GtkWidget* stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_widget_set_hexpand(stack, TRUE);

    gtk_stack_add_titled(GTK_STACK(stack), BuildHomePage(ui), "home", "Home");
    gtk_stack_add_titled(GTK_STACK(stack), BuildGeneralPage(ui), "general", "General");
    gtk_stack_add_titled(GTK_STACK(stack), BuildSlidesPage(ui), "slides", "Slides");
    gtk_stack_add_titled(GTK_STACK(stack), BuildMusicPage(ui), "music", "Music");
    gtk_stack_add_titled(GTK_STACK(stack), BuildNotifPage(ui), "notif", "Notifications");
    gtk_stack_add_titled(GTK_STACK(stack), BuildLauncherPage(ui), "launcher", "Launcher");
    gtk_stack_add_titled(GTK_STACK(stack), BuildFocusPage(ui), "focus", "Focus & Modes");
    gtk_stack_add_titled(GTK_STACK(stack), BuildHotkeysPage(ui), "hotkeys", "Hotkeys");

    GtkWidget* sidebar = gtk_stack_sidebar_new();
    gtk_stack_sidebar_set_stack(GTK_STACK_SIDEBAR(sidebar), GTK_STACK(stack));
    gtk_widget_set_size_request(sidebar, 196, -1);

    gtk_box_append(GTK_BOX(body), sidebar);
    gtk_box_append(GTK_BOX(body), stack);

    GtkWidget* footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start(footer, 16);
    gtk_widget_set_margin_end(footer, 16);
    gtk_widget_set_margin_top(footer, 8);
    gtk_widget_set_margin_bottom(footer, 8);
    ui->statusLabel = gtk_label_new("Ready");
    gtk_widget_set_halign(ui->statusLabel, GTK_ALIGN_START);
    gtk_widget_add_css_class(ui->statusLabel, "row-desc");
    gtk_box_append(GTK_BOX(footer), ui->statusLabel);

    gtk_box_append(GTK_BOX(outer), body);
    gtk_box_append(GTK_BOX(outer), footer);
    gtk_window_set_child(GTK_WINDOW(ui->window), outer);
    gtk_window_present(GTK_WINDOW(ui->window));
}

}  // namespace

int main(int argc, char** argv) {
    ControlApp ui;
    ui.app = gtk_application_new("io.github.singhcodes23.mydock.control", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(ui.app, "activate", G_CALLBACK(&OnActivate), &ui);
    const int status = g_application_run(G_APPLICATION(ui.app), argc, argv);
    g_object_unref(ui.app);
    return status;
}
