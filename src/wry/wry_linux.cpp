/* wry/src/webkitgtk/ — mod.rs, web_context.rs, drag_drop.rs and
 * synthetic_mouse_events.rs: the WebKitGTK backend.
 *
 * Part of the C++ port of wry 0.57.3 (see src/wry/readme.md).
 *
 * WebKitGTK is a soft dependency, the second after libcurl, twice over.
 * Building: cmd/build.ts defines GPUI_HAVE_WEBKITGTK when `pkg-config
 * webkit2gtk-4.1` answers, and without it wry_unsupported.cpp answers the
 * portable API with "there is no webview here" and this file compiles to
 * nothing. Running: only the headers are used here. The program is not linked
 * to WebKitGTK or GTK; the first webview loads them (see LoadWebKit), so one
 * binary starts with or without them installed.
 *
 * What is Rust's and what is not. The Rust crate's X11 path (`new_x11`) is
 * ported: GDK opens its own connection to the X server, a container window
 * is made inside the parent through it, and a GTK window with a vertical box
 * and the WebKitWebView in it is put in that container. Three things differ,
 * each because this tree's Linux window is not tao's:
 *
 *   - GTK's main loop is not the application's. tao's event loop *is* GTK's,
 *     so Rust never pumps anything. Here the X11 loop in
 *     src/gpui/window_linux.cpp turns GLib's default main context through
 *     `EventLoopPrepare` / `EventLoopDispatch` — prepare, query, poll, check,
 *     dispatch, the protocol GLib documents for embedding its context in a
 *     foreign loop — so GTK, GDK's own X connection and WebKit's IPC with
 *     its web process all run on this thread between X11 events.
 *   - The GTK window is a GtkPlug, not a GtkWindow whose GdkWindow has been
 *     swapped for a foreign wrapper of the container. GTK 3 gives a foreign
 *     GdkWindow no frame clock and selects no input on it, so a page in one
 *     neither repaints nor sees the mouse unless something outside GTK drives
 *     both; tao never noticed because its windows are GTK's own. A plug is
 *     GTK's sanctioned way into a foreign X11 window: a real GDK toplevel
 *     made *inside* the container, with a frame clock and its own events.
 *     This file is the embedder side of that, as little of XEmbed as a plug
 *     needs: map it, size it, and hand it the X focus.
 *   - A webview that is not a child gets a container too, sized to the
 *     parent and kept that way from the parent's ConfigureNotify. Rust wraps
 *     the parent itself, which here is the gpui window: GDK would select
 *     ButtonPress on a window gpui already selects it on, which X refuses.
 *
 * The GTK plug takes X11 input focus on click. If the host has focus, X11
 * can deliver keys to its child under the pointer. The GTK plug forwards
 * those keys before GTK needs a focused widget inside the page.
 * WebViewFocusParent returns X input focus to the host when the page owns it.
 */
#include "wry/wry.h"

#if defined(GPUI_HAVE_WEBKITGTK) && GPUI_HAVE_WEBKITGTK

#include <gtk/gtk.h>
#include <gtk/gtkx.h>
#include <gdk/gdkx.h>
#include <webkit2/webkit2.h>
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <unistd.h>
#if defined(GPUI_HAVE_X11_SHAPE)
#include <X11/extensions/shape.h>
#endif
#include <math.h>

// The GTK 3 / WebKitGTK 4.1 API this port targets is the one Rust's
// `webkit2gtk` crate binds, a few of whose calls (the scrollbar appearance,
// `run_javascript` before 2.40) are deprecated in later releases. They still
// work; the warning would be an error under -Werror.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

namespace wry {

using base::logf;
using base::Str;
using base::StrDup;
using base::StrFree;

// ─── WebKitGTK, loaded at run time ──────────────────────────────────────
//
// Every gtk_, gdk_, soup_, jsc_ and webkit_ function this file calls is
// resolved from libwebkit2gtk-4.1.so.0 and what it depends on. X(name) adds a
// slot, and the #define of the same name sends the calls through it, casts
// like GTK_WIDGET() included. The compiler catches a #define without a slot;
// the linker catches a function in neither list.
#define GPUI_WEBKIT_FUNCS(X)                                       \
    X(gdk_display_get_default)                                     \
    X(gdk_display_supports_input_shapes)                           \
    X(gdk_display_supports_shapes)                                 \
    X(gdk_display_sync)                                            \
    X(gdk_drop_finish)                                             \
    X(gdk_event_get_click_count)                                   \
    X(gdk_set_allowed_backends)                                    \
    X(gdk_window_add_filter)                                       \
    X(gdk_window_get_scale_factor)                                 \
    X(gdk_window_input_shape_combine_region)                       \
    X(gdk_window_shape_combine_region)                             \
    X(gdk_x11_window_foreign_new_for_display)                      \
    X(gdk_window_remove_filter)                                    \
    X(gdk_x11_display_error_trap_pop_ignored)                      \
    X(gdk_x11_display_error_trap_push)                             \
    X(gdk_x11_display_get_type)                                    \
    X(gdk_x11_display_get_xdisplay)                                \
    X(gdk_x11_window_get_xid)                                      \
    X(gtk_box_get_type)                                            \
    X(gtk_box_new)                                                 \
    X(gtk_box_pack_start)                                          \
    X(gtk_container_add)                                           \
    X(gtk_container_get_type)                                      \
    X(gtk_disable_setlocale)                                       \
    X(gtk_init_check)                                              \
    X(gtk_plug_new_for_display)                                    \
    X(gtk_selection_data_get_uris)                                 \
    X(gtk_settings_get_default)                                    \
    X(gtk_widget_add_events)                                       \
    X(gtk_widget_destroy)                                          \
    X(gtk_widget_get_allocation)                                   \
    X(gtk_widget_get_scale_factor)                                 \
    X(gtk_widget_get_type)                                         \
    X(gtk_widget_get_visible)                                      \
    X(gtk_widget_get_window)                                       \
    X(gtk_widget_grab_focus)                                       \
    X(gtk_widget_hide)                                             \
    X(gtk_widget_show)                                             \
    X(gtk_widget_show_all)                                         \
    X(gtk_widget_size_allocate)                                    \
    X(gtk_window_get_type)                                         \
    X(gtk_window_new)                                              \
    X(gtk_window_resize)                                           \
    X(gtk_window_set_title)                                        \
    X(jsc_value_to_json)                                           \
    X(jsc_value_to_string)                                         \
    X(soup_cookie_free)                                            \
    X(soup_cookie_get_domain)                                      \
    X(soup_cookie_get_expires)                                     \
    X(soup_cookie_get_http_only)                                   \
    X(soup_cookie_get_name)                                        \
    X(soup_cookie_get_path)                                        \
    X(soup_cookie_get_same_site_policy)                            \
    X(soup_cookie_get_secure)                                      \
    X(soup_cookie_get_value)                                       \
    X(soup_cookie_new)                                             \
    X(soup_cookie_set_expires)                                     \
    X(soup_cookie_set_http_only)                                   \
    X(soup_cookie_set_same_site_policy)                            \
    X(soup_cookie_set_secure)                                      \
    X(soup_message_headers_append)                                 \
    X(soup_message_headers_foreach)                                \
    X(soup_message_headers_new)                                    \
    X(webkit_cookie_manager_add_cookie)                            \
    X(webkit_cookie_manager_add_cookie_finish)                     \
    X(webkit_cookie_manager_delete_cookie)                         \
    X(webkit_cookie_manager_delete_cookie_finish)                  \
    X(webkit_cookie_manager_get_cookies)                           \
    X(webkit_cookie_manager_get_cookies_finish)                    \
    X(webkit_cookie_manager_get_type)                              \
    X(webkit_cookie_manager_set_persistent_storage)                \
    X(webkit_download_cancel)                                      \
    X(webkit_download_get_destination)                             \
    X(webkit_download_get_request)                                 \
    X(webkit_download_set_destination)                             \
    X(webkit_geolocation_permission_request_get_type)              \
    X(webkit_get_major_version)                                    \
    X(webkit_get_micro_version)                                    \
    X(webkit_get_minor_version)                                    \
    X(webkit_input_method_context_set_enable_preedit)              \
    X(webkit_javascript_result_get_js_value)                       \
    X(webkit_navigation_action_get_request)                        \
    X(webkit_navigation_policy_decision_get_navigation_action)     \
    X(webkit_navigation_policy_decision_get_type)                  \
    X(webkit_network_proxy_settings_free)                          \
    X(webkit_network_proxy_settings_new)                           \
    X(webkit_notification_permission_request_get_type)             \
    X(webkit_permission_request_allow)                             \
    X(webkit_permission_request_deny)                              \
    X(webkit_pointer_lock_permission_request_get_type)             \
    X(webkit_policy_decision_ignore)                               \
    X(webkit_policy_decision_use)                                  \
    X(webkit_print_operation_new)                                  \
    X(webkit_print_operation_run_dialog)                           \
    X(webkit_security_manager_register_uri_scheme_as_secure)       \
    X(webkit_settings_set_enable_back_forward_navigation_gestures) \
    X(webkit_settings_set_enable_developer_extras)                 \
    X(webkit_settings_set_enable_javascript)                       \
    X(webkit_settings_set_enable_page_cache)                       \
    X(webkit_settings_set_enable_webaudio)                         \
    X(webkit_settings_set_enable_webgl)                            \
    X(webkit_settings_set_javascript_can_access_clipboard)         \
    X(webkit_settings_set_user_agent)                              \
    X(webkit_uri_request_get_http_headers)                         \
    X(webkit_uri_request_get_uri)                                  \
    X(webkit_uri_request_new)                                      \
    X(webkit_uri_scheme_request_finish_error)                      \
    X(webkit_uri_scheme_request_finish_with_response)              \
    X(webkit_uri_scheme_request_get_http_headers)                  \
    X(webkit_uri_scheme_request_get_http_method)                   \
    X(webkit_uri_scheme_request_get_uri)                           \
    X(webkit_uri_scheme_request_get_web_view)                      \
    X(webkit_uri_scheme_response_new)                              \
    X(webkit_uri_scheme_response_set_content_type)                 \
    X(webkit_uri_scheme_response_set_http_headers)                 \
    X(webkit_uri_scheme_response_set_status)                       \
    X(webkit_user_content_manager_add_script)                      \
    X(webkit_user_content_manager_new)                             \
    X(webkit_user_content_manager_register_script_message_handler) \
    X(webkit_user_media_permission_is_for_audio_device)            \
    X(webkit_user_media_permission_is_for_display_device)          \
    X(webkit_user_media_permission_is_for_video_device)            \
    X(webkit_user_media_permission_request_get_type)               \
    X(webkit_user_script_new)                                      \
    X(webkit_user_script_unref)                                    \
    X(webkit_web_context_get_security_manager)                     \
    X(webkit_web_context_get_website_data_manager)                 \
    X(webkit_web_context_new)                                      \
    X(webkit_web_context_new_ephemeral)                            \
    X(webkit_web_context_new_with_website_data_manager)            \
    X(webkit_web_context_register_uri_scheme)                      \
    X(webkit_web_context_set_automation_allowed)                   \
    X(webkit_web_context_set_use_system_appearance_for_scrollbars) \
    X(webkit_web_context_set_web_extensions_directory)             \
    X(webkit_web_inspector_close)                                  \
    X(webkit_web_inspector_show)                                   \
    X(webkit_web_view_can_go_back)                                 \
    X(webkit_web_view_can_go_forward)                              \
    X(webkit_web_view_get_background_color)                        \
    X(webkit_web_view_get_context)                                 \
    X(webkit_web_view_get_input_method_context)                    \
    X(webkit_web_view_get_inspector)                               \
    X(webkit_web_view_get_settings)                                \
    X(webkit_web_view_get_snapshot)                                \
    X(webkit_web_view_get_snapshot_finish)                         \
    X(webkit_web_view_get_title)                                   \
    X(webkit_web_view_get_type)                                    \
    X(webkit_web_view_get_uri)                                     \
    X(webkit_web_view_get_website_data_manager)                    \
    X(webkit_web_view_go_back)                                     \
    X(webkit_web_view_go_forward)                                  \
    X(webkit_web_view_load_html)                                   \
    X(webkit_web_view_load_request)                                \
    X(webkit_web_view_load_uri)                                    \
    X(webkit_web_view_reload)                                      \
    X(webkit_web_view_set_background_color)                        \
    X(webkit_web_view_set_zoom_level)                              \
    X(webkit_website_data_manager_clear)                           \
    X(webkit_website_data_manager_get_cookie_manager)              \
    X(webkit_website_data_manager_new)                             \
    X(webkit_website_data_manager_set_network_proxy_settings)      \
    X(webkit_website_policies_new_with_policies)

// `evaluate_javascript` replaced `run_javascript` in 2.40. The build's headers
// choose, so a program built with 2.40 or later needs 2.40 or later to run.
#if WEBKIT_CHECK_VERSION(2, 40, 0)
#define GPUI_WEBKIT_SCRIPT_FUNCS(X)        \
    X(webkit_web_view_evaluate_javascript) \
    X(webkit_web_view_evaluate_javascript_finish)
#else
#define GPUI_WEBKIT_SCRIPT_FUNCS(X)          \
    X(webkit_web_view_run_javascript)        \
    X(webkit_web_view_run_javascript_finish) \
    X(webkit_javascript_result_unref)
#endif

// May be missing from the library that is installed: null then.
#if WEBKIT_CHECK_VERSION(2, 42, 0)
#define GPUI_WEBKIT_OPTIONAL_FUNCS(X)        \
    X(webkit_cookie_manager_get_all_cookies) \
    X(webkit_cookie_manager_get_all_cookies_finish)
#else
#define GPUI_WEBKIT_OPTIONAL_FUNCS(X)
#endif

struct WebKitFuncs {
#define X(name) decltype(&::name) name;
    GPUI_WEBKIT_FUNCS(X)
    GPUI_WEBKIT_SCRIPT_FUNCS(X)
    GPUI_WEBKIT_OPTIONAL_FUNCS(X)
#undef X
};
static WebKitFuncs gWebKit = {};

struct WebKitSlot {
    const char* name;
    void** fn;
    bool optional;
};

// In the order of the lists above.
static const WebKitSlot gWebKitSlots[] = {
#define X(name) {#name, (void**)&gWebKit.name, false},
    GPUI_WEBKIT_FUNCS(X) GPUI_WEBKIT_SCRIPT_FUNCS(X)
#undef X
#define X(name) {#name, (void**)&gWebKit.name, true},
        GPUI_WEBKIT_OPTIONAL_FUNCS(X)
#undef X
};

static constexpr const char* kWebKitLib = "libwebkit2gtk-4.1.so.0";

// Where the distributions put it. Asking whether a webview can be had must be
// cheap: loading the library takes tens of milliseconds, hundreds the first
// time after a boot.
static bool WebKitIsInstalled() {
    static const char* const kDirs[] = {
#if defined(__x86_64__)
        "/usr/lib/x86_64-linux-gnu/",
#elif defined(__aarch64__)
        "/usr/lib/aarch64-linux-gnu/",
#endif
        "/usr/lib64/",
        "/usr/lib/",
        "/usr/local/lib64/",
        "/usr/local/lib/",
    };
    for (const char* dir : kDirs) {
        Str path = base::FormatTemp("%s%s", Str(dir), Str(kWebKitLib));
        if (path.s && access(path.s, R_OK) == 0) {
            return true;
        }
    }
    return false;
}

static bool gWebKitTried = false;
static bool gWebKitOk = false;

static bool LoadWebKit() {
    if (gWebKitTried) {
        return gWebKitOk;
    }
    gWebKitTried = true;
    // dlsym on the handle also searches the libraries it depends on: GTK,
    // GDK, libsoup and JavaScriptCore. GTK registers GObject types and cannot
    // be unloaded, so the handle is never closed.
    void* lib = dlopen(kWebKitLib, RTLD_LAZY | RTLD_LOCAL | RTLD_NODELETE);
    if (!lib) {
        const char* err = dlerror();
        WebViewSetLastError("WebKitGTK 4.1 is not installed");
        logf("wry: %s\n", Str(err ? err : "WebKitGTK did not load"));
        return false;
    }
    for (const WebKitSlot& slot : gWebKitSlots) {
        *slot.fn = dlsym(lib, slot.name);
        if (!*slot.fn && !slot.optional) {
            WebViewSetLastError("the installed WebKitGTK is too old");
            logf("wry: %s has no %s\n", Str(kWebKitLib), Str(slot.name));
            return false;
        }
    }
    gWebKitOk = true;
    return true;
}

// clang-format off
#define gdk_display_get_default gWebKit.gdk_display_get_default
#define gdk_display_supports_input_shapes gWebKit.gdk_display_supports_input_shapes
#define gdk_display_supports_shapes gWebKit.gdk_display_supports_shapes
#define gdk_display_sync gWebKit.gdk_display_sync
#define gdk_drop_finish gWebKit.gdk_drop_finish
#define gdk_event_get_click_count gWebKit.gdk_event_get_click_count
#define gdk_set_allowed_backends gWebKit.gdk_set_allowed_backends
#define gdk_window_add_filter gWebKit.gdk_window_add_filter
#define gdk_window_get_scale_factor gWebKit.gdk_window_get_scale_factor
#define gdk_window_input_shape_combine_region gWebKit.gdk_window_input_shape_combine_region
#define gdk_window_shape_combine_region gWebKit.gdk_window_shape_combine_region
#define gdk_x11_window_foreign_new_for_display gWebKit.gdk_x11_window_foreign_new_for_display
#define gdk_window_remove_filter gWebKit.gdk_window_remove_filter
#define gdk_x11_display_error_trap_pop_ignored gWebKit.gdk_x11_display_error_trap_pop_ignored
#define gdk_x11_display_error_trap_push gWebKit.gdk_x11_display_error_trap_push
#define gdk_x11_display_get_type gWebKit.gdk_x11_display_get_type
#define gdk_x11_display_get_xdisplay gWebKit.gdk_x11_display_get_xdisplay
#define gdk_x11_window_get_xid gWebKit.gdk_x11_window_get_xid
#define gtk_box_get_type gWebKit.gtk_box_get_type
#define gtk_box_new gWebKit.gtk_box_new
#define gtk_box_pack_start gWebKit.gtk_box_pack_start
#define gtk_container_add gWebKit.gtk_container_add
#define gtk_container_get_type gWebKit.gtk_container_get_type
#define gtk_disable_setlocale gWebKit.gtk_disable_setlocale
#define gtk_init_check gWebKit.gtk_init_check
#define gtk_plug_new_for_display gWebKit.gtk_plug_new_for_display
#define gtk_selection_data_get_uris gWebKit.gtk_selection_data_get_uris
#define gtk_settings_get_default gWebKit.gtk_settings_get_default
#define gtk_widget_add_events gWebKit.gtk_widget_add_events
#define gtk_widget_destroy gWebKit.gtk_widget_destroy
#define gtk_widget_get_allocation gWebKit.gtk_widget_get_allocation
#define gtk_widget_get_scale_factor gWebKit.gtk_widget_get_scale_factor
#define gtk_widget_get_type gWebKit.gtk_widget_get_type
#define gtk_widget_get_visible gWebKit.gtk_widget_get_visible
#define gtk_widget_get_window gWebKit.gtk_widget_get_window
#define gtk_widget_grab_focus gWebKit.gtk_widget_grab_focus
#define gtk_widget_hide gWebKit.gtk_widget_hide
#define gtk_widget_show gWebKit.gtk_widget_show
#define gtk_widget_show_all gWebKit.gtk_widget_show_all
#define gtk_widget_size_allocate gWebKit.gtk_widget_size_allocate
#define gtk_window_get_type gWebKit.gtk_window_get_type
#define gtk_window_new gWebKit.gtk_window_new
#define gtk_window_resize gWebKit.gtk_window_resize
#define gtk_window_set_title gWebKit.gtk_window_set_title
#define jsc_value_to_json gWebKit.jsc_value_to_json
#define jsc_value_to_string gWebKit.jsc_value_to_string
#define soup_cookie_free gWebKit.soup_cookie_free
#define soup_cookie_get_domain gWebKit.soup_cookie_get_domain
#define soup_cookie_get_expires gWebKit.soup_cookie_get_expires
#define soup_cookie_get_http_only gWebKit.soup_cookie_get_http_only
#define soup_cookie_get_name gWebKit.soup_cookie_get_name
#define soup_cookie_get_path gWebKit.soup_cookie_get_path
#define soup_cookie_get_same_site_policy gWebKit.soup_cookie_get_same_site_policy
#define soup_cookie_get_secure gWebKit.soup_cookie_get_secure
#define soup_cookie_get_value gWebKit.soup_cookie_get_value
#define soup_cookie_new gWebKit.soup_cookie_new
#define soup_cookie_set_expires gWebKit.soup_cookie_set_expires
#define soup_cookie_set_http_only gWebKit.soup_cookie_set_http_only
#define soup_cookie_set_same_site_policy gWebKit.soup_cookie_set_same_site_policy
#define soup_cookie_set_secure gWebKit.soup_cookie_set_secure
#define soup_message_headers_append gWebKit.soup_message_headers_append
#define soup_message_headers_foreach gWebKit.soup_message_headers_foreach
#define soup_message_headers_new gWebKit.soup_message_headers_new
#define webkit_cookie_manager_add_cookie gWebKit.webkit_cookie_manager_add_cookie
#define webkit_cookie_manager_add_cookie_finish gWebKit.webkit_cookie_manager_add_cookie_finish
#define webkit_cookie_manager_delete_cookie gWebKit.webkit_cookie_manager_delete_cookie
#define webkit_cookie_manager_delete_cookie_finish gWebKit.webkit_cookie_manager_delete_cookie_finish
#define webkit_cookie_manager_get_cookies gWebKit.webkit_cookie_manager_get_cookies
#define webkit_cookie_manager_get_cookies_finish gWebKit.webkit_cookie_manager_get_cookies_finish
#define webkit_cookie_manager_get_type gWebKit.webkit_cookie_manager_get_type
#define webkit_cookie_manager_set_persistent_storage gWebKit.webkit_cookie_manager_set_persistent_storage
#define webkit_download_cancel gWebKit.webkit_download_cancel
#define webkit_download_get_destination gWebKit.webkit_download_get_destination
#define webkit_download_get_request gWebKit.webkit_download_get_request
#define webkit_download_set_destination gWebKit.webkit_download_set_destination
#define webkit_geolocation_permission_request_get_type gWebKit.webkit_geolocation_permission_request_get_type
#define webkit_get_major_version gWebKit.webkit_get_major_version
#define webkit_get_micro_version gWebKit.webkit_get_micro_version
#define webkit_get_minor_version gWebKit.webkit_get_minor_version
#define webkit_input_method_context_set_enable_preedit gWebKit.webkit_input_method_context_set_enable_preedit
#define webkit_javascript_result_get_js_value gWebKit.webkit_javascript_result_get_js_value
#define webkit_navigation_action_get_request gWebKit.webkit_navigation_action_get_request
#define webkit_navigation_policy_decision_get_navigation_action gWebKit.webkit_navigation_policy_decision_get_navigation_action
#define webkit_navigation_policy_decision_get_type gWebKit.webkit_navigation_policy_decision_get_type
#define webkit_network_proxy_settings_free gWebKit.webkit_network_proxy_settings_free
#define webkit_network_proxy_settings_new gWebKit.webkit_network_proxy_settings_new
#define webkit_notification_permission_request_get_type gWebKit.webkit_notification_permission_request_get_type
#define webkit_permission_request_allow gWebKit.webkit_permission_request_allow
#define webkit_permission_request_deny gWebKit.webkit_permission_request_deny
#define webkit_pointer_lock_permission_request_get_type gWebKit.webkit_pointer_lock_permission_request_get_type
#define webkit_policy_decision_ignore gWebKit.webkit_policy_decision_ignore
#define webkit_policy_decision_use gWebKit.webkit_policy_decision_use
#define webkit_print_operation_new gWebKit.webkit_print_operation_new
#define webkit_print_operation_run_dialog gWebKit.webkit_print_operation_run_dialog
#define webkit_security_manager_register_uri_scheme_as_secure gWebKit.webkit_security_manager_register_uri_scheme_as_secure
#define webkit_settings_set_enable_back_forward_navigation_gestures gWebKit.webkit_settings_set_enable_back_forward_navigation_gestures
#define webkit_settings_set_enable_developer_extras gWebKit.webkit_settings_set_enable_developer_extras
#define webkit_settings_set_enable_javascript gWebKit.webkit_settings_set_enable_javascript
#define webkit_settings_set_enable_page_cache gWebKit.webkit_settings_set_enable_page_cache
#define webkit_settings_set_enable_webaudio gWebKit.webkit_settings_set_enable_webaudio
#define webkit_settings_set_enable_webgl gWebKit.webkit_settings_set_enable_webgl
#define webkit_settings_set_javascript_can_access_clipboard gWebKit.webkit_settings_set_javascript_can_access_clipboard
#define webkit_settings_set_user_agent gWebKit.webkit_settings_set_user_agent
#define webkit_uri_request_get_http_headers gWebKit.webkit_uri_request_get_http_headers
#define webkit_uri_request_get_uri gWebKit.webkit_uri_request_get_uri
#define webkit_uri_request_new gWebKit.webkit_uri_request_new
#define webkit_uri_scheme_request_finish_error gWebKit.webkit_uri_scheme_request_finish_error
#define webkit_uri_scheme_request_finish_with_response gWebKit.webkit_uri_scheme_request_finish_with_response
#define webkit_uri_scheme_request_get_http_headers gWebKit.webkit_uri_scheme_request_get_http_headers
#define webkit_uri_scheme_request_get_http_method gWebKit.webkit_uri_scheme_request_get_http_method
#define webkit_uri_scheme_request_get_uri gWebKit.webkit_uri_scheme_request_get_uri
#define webkit_uri_scheme_request_get_web_view gWebKit.webkit_uri_scheme_request_get_web_view
#define webkit_uri_scheme_response_new gWebKit.webkit_uri_scheme_response_new
#define webkit_uri_scheme_response_set_content_type gWebKit.webkit_uri_scheme_response_set_content_type
#define webkit_uri_scheme_response_set_http_headers gWebKit.webkit_uri_scheme_response_set_http_headers
#define webkit_uri_scheme_response_set_status gWebKit.webkit_uri_scheme_response_set_status
#define webkit_user_content_manager_add_script gWebKit.webkit_user_content_manager_add_script
#define webkit_user_content_manager_new gWebKit.webkit_user_content_manager_new
#define webkit_user_content_manager_register_script_message_handler gWebKit.webkit_user_content_manager_register_script_message_handler
#define webkit_user_media_permission_is_for_audio_device gWebKit.webkit_user_media_permission_is_for_audio_device
#define webkit_user_media_permission_is_for_display_device gWebKit.webkit_user_media_permission_is_for_display_device
#define webkit_user_media_permission_is_for_video_device gWebKit.webkit_user_media_permission_is_for_video_device
#define webkit_user_media_permission_request_get_type gWebKit.webkit_user_media_permission_request_get_type
#define webkit_user_script_new gWebKit.webkit_user_script_new
#define webkit_user_script_unref gWebKit.webkit_user_script_unref
#define webkit_web_context_get_security_manager gWebKit.webkit_web_context_get_security_manager
#define webkit_web_context_get_website_data_manager gWebKit.webkit_web_context_get_website_data_manager
#define webkit_web_context_new gWebKit.webkit_web_context_new
#define webkit_web_context_new_ephemeral gWebKit.webkit_web_context_new_ephemeral
#define webkit_web_context_new_with_website_data_manager gWebKit.webkit_web_context_new_with_website_data_manager
#define webkit_web_context_register_uri_scheme gWebKit.webkit_web_context_register_uri_scheme
#define webkit_web_context_set_automation_allowed gWebKit.webkit_web_context_set_automation_allowed
#define webkit_web_context_set_use_system_appearance_for_scrollbars gWebKit.webkit_web_context_set_use_system_appearance_for_scrollbars
#define webkit_web_context_set_web_extensions_directory gWebKit.webkit_web_context_set_web_extensions_directory
#define webkit_web_inspector_close gWebKit.webkit_web_inspector_close
#define webkit_web_inspector_show gWebKit.webkit_web_inspector_show
#define webkit_web_view_can_go_back gWebKit.webkit_web_view_can_go_back
#define webkit_web_view_can_go_forward gWebKit.webkit_web_view_can_go_forward
#define webkit_web_view_get_background_color gWebKit.webkit_web_view_get_background_color
#define webkit_web_view_get_context gWebKit.webkit_web_view_get_context
#define webkit_web_view_get_input_method_context gWebKit.webkit_web_view_get_input_method_context
#define webkit_web_view_get_inspector gWebKit.webkit_web_view_get_inspector
#define webkit_web_view_get_settings gWebKit.webkit_web_view_get_settings
#define webkit_web_view_get_snapshot gWebKit.webkit_web_view_get_snapshot
#define webkit_web_view_get_snapshot_finish gWebKit.webkit_web_view_get_snapshot_finish
#define webkit_web_view_get_title gWebKit.webkit_web_view_get_title
#define webkit_web_view_get_type gWebKit.webkit_web_view_get_type
#define webkit_web_view_get_uri gWebKit.webkit_web_view_get_uri
#define webkit_web_view_get_website_data_manager gWebKit.webkit_web_view_get_website_data_manager
#define webkit_web_view_go_back gWebKit.webkit_web_view_go_back
#define webkit_web_view_go_forward gWebKit.webkit_web_view_go_forward
#define webkit_web_view_load_html gWebKit.webkit_web_view_load_html
#define webkit_web_view_load_request gWebKit.webkit_web_view_load_request
#define webkit_web_view_load_uri gWebKit.webkit_web_view_load_uri
#define webkit_web_view_reload gWebKit.webkit_web_view_reload
#define webkit_web_view_set_background_color gWebKit.webkit_web_view_set_background_color
#define webkit_web_view_set_zoom_level gWebKit.webkit_web_view_set_zoom_level
#define webkit_website_data_manager_clear gWebKit.webkit_website_data_manager_clear
#define webkit_website_data_manager_get_cookie_manager gWebKit.webkit_website_data_manager_get_cookie_manager
#define webkit_website_data_manager_new gWebKit.webkit_website_data_manager_new
#define webkit_website_data_manager_set_network_proxy_settings gWebKit.webkit_website_data_manager_set_network_proxy_settings
#define webkit_website_policies_new_with_policies gWebKit.webkit_website_policies_new_with_policies
#define webkit_web_view_evaluate_javascript gWebKit.webkit_web_view_evaluate_javascript
#define webkit_web_view_evaluate_javascript_finish gWebKit.webkit_web_view_evaluate_javascript_finish
#define webkit_web_view_run_javascript gWebKit.webkit_web_view_run_javascript
#define webkit_web_view_run_javascript_finish gWebKit.webkit_web_view_run_javascript_finish
#define webkit_javascript_result_unref gWebKit.webkit_javascript_result_unref
#define webkit_cookie_manager_get_all_cookies gWebKit.webkit_cookie_manager_get_all_cookies
#define webkit_cookie_manager_get_all_cookies_finish gWebKit.webkit_cookie_manager_get_all_cookies_finish
// clang-format on

// <X11/Xlib.h> spells `None` as a macro, so the enumerators named that are
// written here as their value-initialised enum.
static constexpr CookieSameSite kSameSiteNone = CookieSameSite();

static const char* const kWebViewIdKey = "webview_id";
static const char* const kIpcScript =
    "Object.defineProperty(window, 'ipc', { value: Object.freeze({ "
    "postMessage: function(x) { "
    "window.webkit.messageHandlers['ipc'].postMessage(x) } }) })";

// One GCallback type for every signal, whatever its arguments: the cast GLib
// wants, through void* so that -Wcast-function-type has nothing to say.
template <typename F>
static GCallback Cb(F f) {
    return (GCallback)(void*)f;
}

// A C string for GLib. Empty for a null Str — use CStrOrNull where null is
// Rust's `None`.
static const char* CStrTemp(Str s) {
    if (!s.s || len(s) <= 0) {
        return "";
    }
    Str z = base::StrDupTemp(s);
    return z.s ? z.s : "";
}

static const char* CStrOrNull(Str s) {
    return s.s ? CStrTemp(s) : nullptr;
}

static Str FromCTemp(const char* s) {
    return s ? base::StrDupTemp(Str(s)) : Str();
}

// ─── GTK, once ───────────────────────────────────────────────────────────

static bool gGtkTried = false;
static bool gGtkOk = false;

// tao calls `gtk::init` before any window exists; nothing here does, so the
// first webview does it. GDK must reach the X server this tree's window is
// on: with WAYLAND_DISPLAY also set (any Wayland desktop, WSLg) it would
// otherwise pick Wayland, where there is no X11 window to go inside.
static bool EnsureGtk() {
    if (gGtkTried) {
        return gGtkOk;
    }
    gGtkTried = true;
    if (!LoadWebKit()) {
        return false;
    }
    gdk_set_allowed_backends("x11");
    // The host already chose its locale; GTK would only call setlocale again.
    gtk_disable_setlocale();
    if (!gtk_init_check(nullptr, nullptr)) {
        // The sentence the shell matches on contains "X11", which the log
        // line historically did not: a Wayland session fails here.
        WebViewSetLastError("GTK could not open an X11 display");
        logf("wry: GTK could not open the X display\n");
        return false;
    }
    GdkDisplay* display = gdk_display_get_default();
    if (!display || !GDK_IS_X11_DISPLAY(display)) {
        WebViewSetLastError("GTK did not open an X11 display");
        logf("wry: GTK did not open an X11 display\n");
        return false;
    }
    // The default context is this thread's from here on: only its owner may
    // check and dispatch it, which is what EventLoopDispatch does.
    if (!g_main_context_acquire(g_main_context_default())) {
        logf("wry: GLib's main context belongs to another thread\n");
        return false;
    }
    gGtkOk = true;
    return true;
}

static ::Display* XDisplayOf(GdkDisplay* display) {
    return gdk_x11_display_get_xdisplay(GDK_X11_DISPLAY(display));
}

// X errors on GDK's connection end the process unless trapped, and a window
// of ours can vanish with its parent at any time.
struct XTrap {
    GdkDisplay* display;
    explicit XTrap(GdkDisplay* d) : display(d) {
        gdk_x11_display_error_trap_push(display);
    }
    ~XTrap() { gdk_x11_display_error_trap_pop_ignored(display); }
};

// ─── the loop GTK runs on ────────────────────────────────────────────────

static Vec<PollFd> gPollFds;
static int gPollCount = 0;
static int gMaxPriority = 0;
static bool gPrepared = false;

static_assert(sizeof(PollFd) == sizeof(GPollFD), "GPollFD layout");

int EventLoopPrepare(PollFd** fds, int* timeoutMs) {
    *fds = nullptr;
    if (!gGtkOk) {
        return 0;
    }
    GMainContext* context = g_main_context_default();
    g_main_context_prepare(context, &gMaxPriority);
    int timeout = -1;
    // Query says how many descriptors there are even when they do not fit,
    // and is asked again with room for them all.
    int room = gPollFds.cap > 0 ? gPollFds.cap : 0;
    for (;;) {
        int n = g_main_context_query(context, gMaxPriority, &timeout,
                                     (GPollFD*)gPollFds.els, room);
        if (n <= room) {
            gPollCount = n;
            break;
        }
        if (!VecReserve(gPollFds, n)) {
            gPollCount = 0;
            break;
        }
        room = n;
    }
    for (int i = 0; i < gPollCount; i++) {
        gPollFds.els[i].revents = 0;
    }
    gPrepared = true;
    if (timeout >= 0 && (*timeoutMs < 0 || timeout < *timeoutMs)) {
        *timeoutMs = timeout;
    }
    *fds = gPollFds.els;
    return gPollCount;
}

void EventLoopDispatch() {
    if (!gPrepared) {
        return;
    }
    gPrepared = false;
    GMainContext* context = g_main_context_default();
    if (g_main_context_check(context, gMaxPriority, (GPollFD*)gPollFds.els,
                             gPollCount)) {
        g_main_context_dispatch(context);
    }
}

// Rust's cookie calls spin `gtk::main_iteration` until the answer is in.
// A pump between EventLoopPrepare and EventLoopDispatch runs the context's
// own prepare/check/dispatch, so the host's prepared state no longer
// describes the context; the next EventLoopDispatch must not check with it.
static void PumpUntil(const bool* done) {
    gPrepared = false;
    while (!*done) {
        g_main_context_iteration(nullptr, TRUE);
    }
}

// ─── the webview ─────────────────────────────────────────────────────────

struct WebView;

// `related_webviews`: a page's `window.open` that the handler allowed, in a
// GTK window of its own.
struct RelatedWebView {
    GtkWidget* window;
    WebView* webview;
};

struct DownloadState;

enum class DragState : uint8_t {
    Left,
    Entered,
    Leaving,
};

struct WebView : WebViewHandlers {
    Str id;
    WebKitWebView* webview = nullptr; // our reference; the widget may die
    WebKitWebContext* context = nullptr;
    WebKitUserContentManager* manager = nullptr;
    GCancellable* cancellable = nullptr;

    // `X11Data`, plus the plug.
    bool hasX11 = false;
    bool isChild = false;
    GdkDisplay* display = nullptr;
    ::Display* xdisplay = nullptr;
    ::Window x11Window = 0;
    ::Window x11Document = 0;
    GdkWindow* clipWindow = nullptr;
    ::Window parentWindow = 0;
    GtkWidget* gtkWindow = nullptr;
    bool followsParent = false;
    WebView* nextX11 = nullptr;

    bool inspectorOpen = false;
    // The page zoom the application asked for. `match_scale_factor` multiplies
    // it by GPUI's scale over GDK's integer one, and a later scale match must
    // not wipe it.
    double userZoom = 1;
    float matchedScale = 1;

    // `pending_scripts`: an eval before the first navigation commits has
    // nothing to run in, so it is held and replayed on commit. Rust keeps an
    // `Option<Vec<String>>` and takes the option to close it.
    Vec<Str> pendingScripts;
    bool pendingOpen = true;

    WebViewPageClick pageClick = nullptr;
    void* pageClickUser = nullptr;

    // drag_drop.rs's `DragDropController`.
    DragState dragState = DragState::Left;
    Vec<Str> dragPaths;
    bool hasDragPaths = false;
    int dragX = 0;
    int dragY = 0;
    guint dragLeaveIdle = 0;

    // synthetic_mouse_events.rs's `BackForwardState`.
    uint8_t bfState = 0;

    Vec<RelatedWebView> related;
    Vec<DownloadState*> downloads;
};

static Str UriTemp(WebKitWebView* webview) {
    return FromCTemp(webkit_web_view_get_uri(webview));
}

// ─── scripts ─────────────────────────────────────────────────────────────

struct EvalCall {
    void* ctx;
    void (*callback)(void* ctx, Str result);
};

static void OnEvalDone(GObject* source, GAsyncResult* result, gpointer data) {
    EvalCall* call = (EvalCall*)data;
    GError* error = nullptr;
#if WEBKIT_CHECK_VERSION(2, 40, 0)
    JSCValue* value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(source), result, &error);
#else
    WebKitJavascriptResult* js = webkit_web_view_run_javascript_finish(
        WEBKIT_WEB_VIEW(source), result, &error);
    JSCValue* value = nullptr;
    if (js) {
        value =
            (JSCValue*)g_object_ref(webkit_javascript_result_get_js_value(js));
        webkit_javascript_result_unref(js);
    }
#endif
    bool cancelled =
        error && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    // `result.map(|r| r.js_value().and_then(|js| js.to_json(0)))`, and an
    // empty string for anything that did not make it.
    char* json = value ? jsc_value_to_json(value, 0) : nullptr;
    if (call && call->callback && !cancelled) {
        call->callback(call->ctx, json ? Str(json) : Str());
    }
    g_free(json);
    if (value) {
        g_object_unref(value);
    }
    if (error) {
        g_error_free(error);
    }
    delete call;
}

static void RunJavascript(WebView* wv, Str js, void* ctx,
                          void (*callback)(void* ctx, Str result)) {
    EvalCall* call = nullptr;
    if (callback) {
        call = new EvalCall{ctx, callback};
    }
#if WEBKIT_CHECK_VERSION(2, 40, 0)
    webkit_web_view_evaluate_javascript(wv->webview, CStrTemp(js), -1, nullptr,
                                        nullptr, wv->cancellable,
                                        call ? OnEvalDone : nullptr, call);
#else
    webkit_web_view_run_javascript(wv->webview, CStrTemp(js), wv->cancellable,
                                   call ? OnEvalDone : nullptr, call);
#endif
}

static void FlushPendingScripts(WebView* wv) {
    if (!wv->pendingOpen) {
        return;
    }
    wv->pendingOpen = false;
    for (int i = 0; i < len(wv->pendingScripts); i++) {
        RunJavascript(wv, wv->pendingScripts[i], nullptr, nullptr);
    }
    StrVecFree(&wv->pendingScripts);
}

// `InnerWebView::init`.
static bool AddUserScript(WebView* wv, Str js, bool forMainFrameOnly) {
    if (!wv->manager) {
        logf("wry: the webview has no user content manager\n");
        return false;
    }
    WebKitUserScript* script = webkit_user_script_new(
        CStrTemp(js),
        forMainFrameOnly ? WEBKIT_USER_CONTENT_INJECT_TOP_FRAME
                         : WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr);
    webkit_user_content_manager_add_script(wv->manager, script);
    webkit_user_script_unref(script);
    return true;
}

// ─── the X focus ─────────────────────────────────────────────────────────

static ::Window PlugXid(WebView* wv) {
    if (!wv->gtkWindow) {
        return 0;
    }
    GdkWindow* window = gtk_widget_get_window(wv->gtkWindow);
    return window ? gdk_x11_window_get_xid(window) : 0;
}

static ::Window XInputFocus(WebView* wv) {
    ::Window focus = 0;
    int revert = 0;
    XGetInputFocus(wv->xdisplay, &focus, &revert);
    return focus;
}

static bool OwnsXFocus(WebView* wv) {
    ::Window focus = XInputFocus(wv);
    return focus != 0 && (focus == PlugXid(wv) || focus == wv->x11Window ||
                          focus == wv->x11Document);
}

static bool XFocusWithinHost(WebView* wv, ::Window focus) {
    XTrap trap(wv->display);
    // None and PointerRoot are not window IDs.
    while (focus > PointerRoot) {
        if (focus == wv->parentWindow) return true;
        ::Window root = 0;
        ::Window parent = 0;
        ::Window* children = nullptr;
        unsigned int count = 0;
        Status ok =
            XQueryTree(wv->xdisplay, focus, &root, &parent, &children, &count);
        if (children) XFree(children);
        if (!ok || parent == root) return false;
        focus = parent;
    }
    return false;
}

static void GiveXFocus(WebView* wv, Time time) {
    if (!wv->hasX11) {
        return;
    }
    ::Window plug = PlugXid(wv);
    if (!plug) {
        return;
    }
    XTrap trap(wv->display);
    XSetInputFocus(wv->xdisplay, plug, RevertToParent, time);
    XFlush(wv->xdisplay);
}

static gboolean OnPageKey(GtkWidget*, GdkEventKey* event, gpointer data) {
    auto* wv = (WebView*)data;
    if (!wv->hasX11) return FALSE;
    ::Window plug = PlugXid(wv);
    if (!plug || XInputFocus(wv) == plug) return FALSE;

    XEvent forward = {};
    XKeyEvent& key = forward.xkey;
    key.type = event->type == GDK_KEY_PRESS ? KeyPress : KeyRelease;
    key.send_event = True;
    key.display = wv->xdisplay;
    key.window = wv->parentWindow;
    key.root = DefaultRootWindow(wv->xdisplay);
    key.time = event->time;
    // GDK shares X11's modifier and button bits. XKB stores the group above
    // them in the core event state.
    key.state = (event->state & 0x1fff) | ((event->group & 3u) << 13);
    key.keycode = event->hardware_keycode;
    key.same_screen = True;
    XTrap trap(wv->display);
    XSendEvent(wv->xdisplay, key.window, False, NoEventMask, &forward);
    XFlush(wv->xdisplay);
    return TRUE;
}

// ─── signal handlers ─────────────────────────────────────────────────────

static void OnClose(WebKitWebView* webview, gpointer) {
    // `connect_close(|webview| webview.destroy())`: `window.close()`.
    gtk_widget_destroy(GTK_WIDGET(webview));
}

static void OnTitle(GObject*, GParamSpec*, gpointer data) {
    WebView* wv = (WebView*)data;
    if (wv->documentTitleChangedHandler) {
        wv->documentTitleChangedHandler(
            wv->ctx, FromCTemp(webkit_web_view_get_title(wv->webview)));
    }
}

static gboolean OnWryPermissionRequest(WebKitWebView*,
                                       WebKitPermissionRequest* request,
                                       gpointer data) {
    WebView* wv = (WebView*)data;
    PermissionResponse decision;
    if (WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request)) {
        auto* media = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(request);
        if (webkit_user_media_permission_is_for_display_device(media)) {
            decision =
                wv->permissionHandler(wv->ctx, PermissionKind::DisplayCapture);
        } else {
            bool audio =
                webkit_user_media_permission_is_for_audio_device(media);
            bool video =
                webkit_user_media_permission_is_for_video_device(media);
            decision = WebViewMediaPermission(wv, audio, video);
        }
    } else {
        PermissionKind kind = PermissionKind::Other;
        if (WEBKIT_IS_GEOLOCATION_PERMISSION_REQUEST(request)) {
            kind = PermissionKind::Geolocation;
        } else if (WEBKIT_IS_NOTIFICATION_PERMISSION_REQUEST(request)) {
            kind = PermissionKind::Notifications;
        } else if (WEBKIT_IS_POINTER_LOCK_PERMISSION_REQUEST(request)) {
            kind = PermissionKind::PointerLock;
        }
        decision = wv->permissionHandler(wv->ctx, kind);
    }
    if (decision == PermissionResponse::Default) return FALSE;
    if (decision == PermissionResponse::Allow) {
        webkit_permission_request_allow(request);
    } else {
        webkit_permission_request_deny(request);
    }
    return TRUE;
}

static void OnLoadChanged(WebKitWebView* webview, WebKitLoadEvent event,
                          gpointer data) {
    WebView* wv = (WebView*)data;
    if (event == WEBKIT_LOAD_COMMITTED) {
        if (wv->onPageLoadHandler) {
            wv->onPageLoadHandler(wv->ctx, PageLoadEvent::Started,
                                  UriTemp(webview));
        }
        FlushPendingScripts(wv);
    } else if (event == WEBKIT_LOAD_FINISHED && wv->onPageLoadHandler) {
        wv->onPageLoadHandler(wv->ctx, PageLoadEvent::Finished,
                              UriTemp(webview));
    }
}

static gboolean OnDecidePolicy(WebKitWebView*, WebKitPolicyDecision* decision,
                               WebKitPolicyDecisionType type, gpointer data) {
    WebView* wv = (WebView*)data;
    if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION ||
        !wv->navigationHandler) {
        return FALSE;
    }
    WebKitNavigationAction* action =
        webkit_navigation_policy_decision_get_navigation_action(
            WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    WebKitURIRequest* request =
        action ? webkit_navigation_action_get_request(action) : nullptr;
    const char* uri = request ? webkit_uri_request_get_uri(request) : nullptr;
    if (!uri) {
        return FALSE;
    }
    if (wv->navigationHandler(wv->ctx, FromCTemp(uri))) {
        webkit_policy_decision_use(decision);
    } else {
        webkit_policy_decision_ignore(decision);
    }
    return TRUE;
}

static void OnScriptMessage(WebKitUserContentManager*,
                            WebKitJavascriptResult* result, gpointer data) {
    WebView* wv = (WebView*)data;
    JSCValue* value =
        result ? webkit_javascript_result_get_js_value(result) : nullptr;
    if (!value || !wv->ipcHandler) {
        return;
    }
    char* body = jsc_value_to_string(value);
    wv->ipcHandler(wv->ctx, UriTemp(wv->webview), body ? Str(body) : Str());
    g_free(body);
}

static gboolean OnInspectorBringToFront(WebKitWebInspector*, gpointer data) {
    ((WebView*)data)->inspectorOpen = true;
    return FALSE;
}

static void OnInspectorClosed(WebKitWebInspector*, gpointer data) {
    ((WebView*)data)->inspectorOpen = false;
}

// synthetic_mouse_events.rs.
static const uint8_t kBack = 1;
static const uint8_t kForward = 2;

static void DispatchSyntheticMouse(WebView* wv, GdkEventButton* event,
                                   bool pressed) {
    SyntheticMouseEvent ev;
    ev.pressed = pressed;
    ev.button = (int)event->button;
    ev.x = (int)event->x;
    ev.y = (int)event->y;
    guint state = event->state;
    ev.buttons = ((state & GDK_BUTTON1_MASK) ? 1 : 0) +
                 ((state & GDK_BUTTON3_MASK) ? 2 : 0) +
                 ((state & GDK_BUTTON2_MASK) ? 4 : 0) +
                 ((wv->bfState & kBack) ? 8 : 0) +
                 ((wv->bfState & kForward) ? 16 : 0);
    // `event.click_count().unwrap_or(1)`.
    guint clicks = 1;
    if (!gdk_event_get_click_count((GdkEvent*)event, &clicks)) {
        clicks = 1;
    }
    ev.detail = (int)clicks;
    ev.ctrlKey = (state & GDK_CONTROL_MASK) != 0;
    ev.altKey = (state & GDK_MOD1_MASK) != 0;
    ev.shiftKey = (state & GDK_SHIFT_MASK) != 0;
    ev.metaKey = (state & GDK_SUPER_MASK) != 0;
    RunJavascript(wv, SyntheticMouseEventJsTemp(&ev), nullptr, nullptr);
}

static gboolean OnButtonPress(GtkWidget*, GdkEventButton* event,
                              gpointer data) {
    WebView* wv = (WebView*)data;
    // The GTK plug takes the keyboard when the page is clicked.
    if (wv->hasX11) {
        GiveXFocus(wv, event->time);
        gtk_widget_grab_focus(GTK_WIDGET(wv->webview));
    }
    if (event->button == 8 || event->button == 9) {
        wv->bfState |= event->button == 8 ? kBack : kForward;
        DispatchSyntheticMouse(wv, event, true);
        return TRUE;
    }
    // Buttons 1-3 also go to GPUI. The page still receives the press.
    if (wv->pageClick && event->type == GDK_BUTTON_PRESS &&
        (event->button == 1 || event->button == 2 || event->button == 3)) {
        float scale =
            (float)gtk_widget_get_scale_factor(GTK_WIDGET(wv->webview));
        wv->pageClick(wv->pageClickUser, (int)event->button, (float)event->x,
                      (float)event->y, scale);
    }
    return FALSE;
}

static gboolean OnButtonRelease(GtkWidget*, GdkEventButton* event,
                                gpointer data) {
    WebView* wv = (WebView*)data;
    if (event->button == 8 || event->button == 9) {
        wv->bfState &= (uint8_t)~(event->button == 8 ? kBack : kForward);
        DispatchSyntheticMouse(wv, event, false);
        return TRUE;
    }
    return FALSE;
}

// drag_drop.rs.
static void OnDragDataReceived(GtkWidget*, GdkDragContext*, gint, gint,
                               GtkSelectionData* data, guint info, guint,
                               gpointer user) {
    WebView* wv = (WebView*)user;
    if (info != 2) {
        return;
    }
    gchar** uris = gtk_selection_data_get_uris(data);
    Vec<Str> paths;
    for (int i = 0; uris && uris[i]; i++) {
        VecAppend(paths, StrDup(PathFromFileUriTemp(Str(uris[i]))));
    }
    g_strfreev(uris);
    wv->dragState = DragState::Entered;
    DragDropEvent ev;
    ev.kind = DragDropKind::Enter;
    ev.paths = paths.els;
    ev.pathCount = len(paths);
    ev.x = wv->dragX;
    ev.y = wv->dragY;
    wv->dragDropHandler(wv->ctx, &ev);
    StrVecFree(&wv->dragPaths);
    wv->dragPaths = paths;
    wv->hasDragPaths = true;
}

static gboolean OnDragMotion(GtkWidget*, GdkDragContext*, gint x, gint y, guint,
                             gpointer user) {
    WebView* wv = (WebView*)user;
    if (wv->dragState == DragState::Entered) {
        DragDropEvent ev;
        ev.kind = DragDropKind::Over;
        ev.x = x;
        ev.y = y;
        wv->dragDropHandler(wv->ctx, &ev);
    } else {
        wv->dragX = x;
        wv->dragY = y;
    }
    return FALSE;
}

static gboolean OnDragDrop(GtkWidget*, GdkDragContext* context, gint x, gint y,
                           guint time, gpointer user) {
    WebView* wv = (WebView*)user;
    if (wv->dragState != DragState::Leaving || !wv->hasDragPaths) {
        return FALSE;
    }
    Vec<Str> paths = wv->dragPaths;
    wv->dragPaths = Vec<Str>();
    wv->hasDragPaths = false;
    gdk_drop_finish(context, TRUE, time);
    wv->dragState = DragState::Left;
    DragDropEvent ev;
    ev.kind = DragDropKind::Drop;
    ev.paths = paths.els;
    ev.pathCount = len(paths);
    ev.x = x;
    ev.y = y;
    bool handled = wv->dragDropHandler(wv->ctx, &ev);
    StrVecFree(&paths);
    return handled ? TRUE : FALSE;
}

static gboolean OnDragLeaveIdle(gpointer user) {
    WebView* wv = (WebView*)user;
    wv->dragLeaveIdle = 0;
    if (wv->dragState == DragState::Leaving) {
        wv->dragState = DragState::Left;
        DragDropEvent ev;
        ev.kind = DragDropKind::Leave;
        wv->dragDropHandler(wv->ctx, &ev);
    }
    return G_SOURCE_REMOVE;
}

static void OnDragLeave(GtkWidget*, GdkDragContext*, guint, gpointer user) {
    WebView* wv = (WebView*)user;
    if (wv->dragState == DragState::Left) {
        return;
    }
    // GTK sends drag-leave before drag-drop, so whether this is a leave or
    // the start of a drop is only known once the drop has had its turn.
    wv->dragState = DragState::Leaving;
    if (!wv->dragLeaveIdle) {
        wv->dragLeaveIdle = g_idle_add(OnDragLeaveIdle, wv);
    }
}

// ─── downloads (web_context.rs) ──────────────────────────────────────────

// Rust shares one `failed` flag between every download of a context, so a
// failed download marks every later one failed too; it is per download here.
struct DownloadState {
    WebView* wv;
    WebKitDownload* download;
    bool failed;
};

static void ForgetDownload(DownloadState* state) {
    WebView* wv = state->wv;
    for (int i = 0; i < len(wv->downloads); i++) {
        if (wv->downloads[i] == state) {
            wv->downloads.els[i] = wv->downloads.els[len(wv->downloads) - 1];
            wv->downloads.len--;
            break;
        }
    }
    g_signal_handlers_disconnect_by_data(state->download, state);
    g_object_unref(state->download);
    delete state;
}

static Str DownloadUriTemp(WebKitDownload* download) {
    WebKitURIRequest* request = webkit_download_get_request(download);
    return request ? FromCTemp(webkit_uri_request_get_uri(request)) : Str();
}

static gboolean OnDecideDestination(WebKitDownload* download, gchar* suggested,
                                    gpointer data) {
    DownloadState* state = (DownloadState*)data;
    WebView* wv = state->wv;
    Str uri = DownloadUriTemp(download);
    if (!uri.s || !wv->downloadStartedHandler) {
        return TRUE;
    }
    // `dirs::download_dir()`, else the current directory.
    const char* dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    char* cwd = nullptr;
    if (!dir) {
        cwd = g_get_current_dir();
        dir = cwd;
    }
    Str stem;
    Str ext;
    DownloadFileNameParts(uri, suggested ? Str(suggested) : Str(), &stem, &ext);
    char* path = g_build_filename(
        dir, CStrTemp(base::FormatTemp("%s%s", stem, ext)), nullptr);
    // WebView2 does not overwrite a file but numbers the new one; Rust does
    // the same here.
    for (int counter = 1; g_file_test(path, G_FILE_TEST_EXISTS); counter++) {
        g_free(path);
        path = g_build_filename(
            dir, CStrTemp(base::FormatTemp("%s (%d)%s", stem, counter, ext)),
            nullptr);
    }
    g_free(cwd);
    Str dest = FromCTemp(path);
    g_free(path);
    if (wv->downloadStartedHandler(wv->ctx, uri, &dest)) {
        webkit_download_set_destination(download, CStrTemp(dest));
    } else {
        webkit_download_cancel(download);
    }
    return TRUE;
}

static void OnDownloadFailed(WebKitDownload*, GError*, gpointer data) {
    ((DownloadState*)data)->failed = true;
}

static void OnDownloadFinished(WebKitDownload* download, gpointer data) {
    DownloadState* state = (DownloadState*)data;
    WebView* wv = state->wv;
    Str uri = DownloadUriTemp(download);
    if (wv->downloadCompletedHandler && uri.s) {
        Str path = state->failed
                       ? Str()
                       : FromCTemp(webkit_download_get_destination(download));
        wv->downloadCompletedHandler(wv->ctx, uri, path.s ? &path : nullptr,
                                     !state->failed);
    }
    ForgetDownload(state);
}

static void OnDownloadStarted(WebKitWebContext*, WebKitDownload* download,
                              gpointer data) {
    WebView* wv = (WebView*)data;
    DownloadState* state = new DownloadState{wv, download, false};
    g_object_ref(download);
    VecAppend(wv->downloads, state);
    g_signal_connect(download, "decide-destination", Cb(OnDecideDestination),
                     state);
    g_signal_connect(download, "failed", Cb(OnDownloadFailed), state);
    g_signal_connect(download, "finished", Cb(OnDownloadFinished), state);
}

// ─── custom protocols (web_context.rs) ───────────────────────────────────

struct ProtocolHandler {
    Str name;
    Str webviewId;
    void* ctx;
    void (*handler)(void* ctx, Str id, const Request* request,
                    RequestResponder* responder);
};

static void FreeProtocolHandler(gpointer data) {
    ProtocolHandler* p = (ProtocolHandler*)data;
    StrFree(p->name);
    StrFree(p->webviewId);
    delete p;
}

struct RequestResponder {
    WebKitURISchemeRequest* request;
};

static void CollectHeader(const char* name, const char* value, gpointer data) {
    Header h;
    h.name = FromCTemp(name);
    h.value = FromCTemp(value);
    VecAppend(*(Vec<Header>*)data, h);
}

static void OnUriScheme(WebKitURISchemeRequest* request, gpointer data) {
    ProtocolHandler* p = (ProtocolHandler*)data;
    const char* uri = webkit_uri_scheme_request_get_uri(request);
    if (!uri) {
        GError* error = g_error_new_literal(G_FILE_ERROR, G_FILE_ERROR_EXIST,
                                            "Could not get uri.");
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
        return;
    }
    Vec<Header> headers;
    SoupMessageHeaders* h = webkit_uri_scheme_request_get_http_headers(request);
    if (h) {
        soup_message_headers_foreach(h, CollectHeader, &headers);
    }
    const char* method = webkit_uri_scheme_request_get_http_method(request);
    Request req;
    req.uri = FromCTemp(uri);
    req.method = method ? FromCTemp(method) : StrL("GET");
    req.headers = headers.els;
    req.headerCount = len(headers);
    // The body is the `linux-body` feature's, which gpui-wry does not turn
    // on: Rust hands its handler an empty one.

    // `request.web_view().data(WEBVIEW_ID)`.
    Str id;
    WebKitWebView* webview = webkit_uri_scheme_request_get_web_view(request);
    if (webview) {
        id = FromCTemp(
            (const char*)g_object_get_data(G_OBJECT(webview), kWebViewIdKey));
    }
    RequestResponder* responder = new RequestResponder{request};
    g_object_ref(request);
    p->handler(p->ctx, id, &req, responder);
    VecReset(headers);
}

struct PendingResponse {
    WebKitURISchemeRequest* request;
    int status;
    Vec<Header> headers; // heap strings
    GBytes* body;
};

static gboolean FinishResponse(gpointer data) {
    PendingResponse* r = (PendingResponse*)data;
    GInputStream* input = g_memory_input_stream_new_from_bytes(r->body);
    WebKitURISchemeResponse* response = webkit_uri_scheme_response_new(
        input, (gint64)g_bytes_get_size(r->body));
    webkit_uri_scheme_response_set_status(response, (guint)r->status, nullptr);
    SoupMessageHeaders* headers =
        soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
    for (int i = 0; i < len(r->headers); i++) {
        const char* name = CStrTemp(r->headers[i].name);
        const char* value = CStrTemp(r->headers[i].value);
        if (g_ascii_strcasecmp(name, "content-type") == 0) {
            webkit_uri_scheme_response_set_content_type(response, value);
        }
        soup_message_headers_append(headers, name, value);
    }
    webkit_uri_scheme_response_set_http_headers(response, headers);
    webkit_uri_scheme_request_finish_with_response(r->request, response);
    g_object_unref(response);
    g_object_unref(input);
    g_object_unref(r->request);
    g_bytes_unref(r->body);
    for (int i = 0; i < len(r->headers); i++) {
        StrFree(r->headers[i].name);
        StrFree(r->headers[i].value);
    }
    VecReset(r->headers);
    delete r;
    return G_SOURCE_REMOVE;
}

void Respond(RequestResponder* responder, const Response* response) {
    if (!responder) {
        return;
    }
    // Everything is copied here, on the caller's thread, and the request is
    // finished on the main context — `MainContext::default().invoke`, which
    // runs at once when this is already the main thread.
    PendingResponse* r = new PendingResponse();
    r->request = responder->request;
    r->status = response ? response->status : 500;
    if (response) {
        for (int i = 0; i < response->headerCount; i++) {
            Header h;
            h.name = StrDup(response->headers[i].name);
            h.value = StrDup(response->headers[i].value);
            VecAppend(r->headers, h);
        }
    }
    r->body = g_bytes_new(response ? response->body : nullptr,
                          response && response->body ? response->bodyLen : 0);
    delete responder;
    g_main_context_invoke(nullptr, FinishResponse, r);
}

// ─── construction ────────────────────────────────────────────────────────

// `WebContextImpl::new` / `new_ephemeral` / `create_context`.
static WebKitWebContext* NewWebContext(const WebViewAttributes* attrs) {
    WebKitWebContext* context = nullptr;
    if (attrs->incognito) {
        context = webkit_web_context_new_ephemeral();
    } else if (len(attrs->dataDirectory) > 0) {
        const char* dir = CStrTemp(attrs->dataDirectory);
        WebKitWebsiteDataManager* manager = webkit_website_data_manager_new(
            "base-data-directory", dir, nullptr);
        WebKitCookieManager* cookies =
            webkit_website_data_manager_get_cookie_manager(manager);
        if (cookies) {
            char* path = g_build_filename(dir, "cookies", nullptr);
            webkit_cookie_manager_set_persistent_storage(
                cookies, path, WEBKIT_COOKIE_PERSISTENT_STORAGE_TEXT);
            g_free(path);
        }
        context = webkit_web_context_new_with_website_data_manager(manager);
        g_object_unref(manager);
    } else {
        context = webkit_web_context_new();
    }
    // Automation stays off, so the `ApplicationInfo` Rust builds for it is
    // never used and is not built here.
    webkit_web_context_set_automation_allowed(context, FALSE);
    return context;
}

// Rust's `WebContext::register_uri_scheme`, which also marks the scheme
// secure.
static void RegisterProtocols(WebView* wv, const WebViewAttributes* attrs) {
    WebKitSecurityManager* security =
        webkit_web_context_get_security_manager(wv->context);
    for (int i = 0; i < attrs->customProtocolCount; i++) {
        const CustomProtocol& cp = attrs->customProtocols[i];
        bool duplicate = false;
        for (int j = 0; j < i; j++) {
            if (base::StrEq(attrs->customProtocols[j].name, cp.name)) {
                duplicate = true;
            }
        }
        if (duplicate || !cp.handler) {
            // `Error::DuplicateCustomProtocol`.
            logf("wry: custom protocol '%s' skipped\n", cp.name);
            continue;
        }
        const char* scheme = CStrTemp(cp.name);
        if (security) {
            webkit_security_manager_register_uri_scheme_as_secure(security,
                                                                  scheme);
        }
        ProtocolHandler* p = new ProtocolHandler();
        p->name = StrDup(cp.name);
        p->webviewId = StrDup(wv->id);
        p->ctx = cp.ctx;
        p->handler = cp.handler;
        webkit_web_context_register_uri_scheme(wv->context, scheme, OnUriScheme,
                                               p, FreeProtocolHandler);
    }
}

static void SetWebviewSettings(WebView* wv, const WebViewAttributes* attrs) {
    // Disable input preedit, so fcitx's editor anchors at the caret.
    WebKitInputMethodContext* im =
        webkit_web_view_get_input_method_context(wv->webview);
    if (im) {
        webkit_input_method_context_set_enable_preedit(im, FALSE);
    }
    webkit_web_context_set_use_system_appearance_for_scrollbars(wv->context,
                                                                FALSE);
    WebKitSettings* settings = webkit_web_view_get_settings(wv->webview);
    if (!settings) {
        return;
    }
    webkit_settings_set_enable_webgl(settings, TRUE);
    webkit_settings_set_enable_webaudio(settings, TRUE);
    webkit_settings_set_enable_back_forward_navigation_gestures(
        settings, attrs->backForwardNavigationGestures);
    if (attrs->clipboard) {
        webkit_settings_set_javascript_can_access_clipboard(settings, TRUE);
    }
    webkit_settings_set_enable_page_cache(settings, TRUE);
    webkit_settings_set_user_agent(settings, CStrOrNull(attrs->userAgent));
    if (attrs->devtools) {
        webkit_settings_set_enable_developer_extras(settings, TRUE);
    }
    if (attrs->javascriptDisabled) {
        webkit_settings_set_enable_javascript(settings, FALSE);
    }
}

static WebView* NewGtk(GtkWidget* container, const WebViewAttributes* attrs,
                       WebKitWebView* relatedView);

// The window's own destroy is already under way when it is the one that
// says the related view is gone, and must not be started again.
static void FreeRelated(WebView* wv, int index, bool destroyWindow);

// libcanberra-gtk-module, loaded by GNOME into GTK processes, plays a
// "window-close" sound when this window is hidden. By the time that sound
// runs, the X window is gone and GDK aborts on BadWindow. The module skips
// a widget whose object data "gnome_disable_sound_events" is set, which is
// what ca_gtk_widget_disable_sounds does, without linking libcanberra.
static void DisableFeedbackSounds(GtkWidget* widget) {
    if (!widget) {
        return;
    }
    static int marker = 1;
    g_object_set_data_full(G_OBJECT(widget), "gnome_disable_sound_events",
                           &marker, nullptr);
}

static void OnRelatedWindowDestroy(GtkWidget* window, gpointer data) {
    WebView* wv = (WebView*)data;
    for (int i = 0; i < len(wv->related); i++) {
        if (wv->related[i].window == window) {
            FreeRelated(wv, i, false);
            return;
        }
    }
}

static GtkWidget* OnCreate(WebKitWebView* webview,
                           WebKitNavigationAction* action, gpointer data) {
    WebView* wv = (WebView*)data;
    WebKitURIRequest* request = webkit_navigation_action_get_request(action);
    const char* uri = request ? webkit_uri_request_get_uri(request) : nullptr;
    if (!uri || !wv->newWindowReqHandler) {
        return nullptr;
    }
    NewWindowFeatures features;
    features.opener = wv;
    WebView* created = nullptr;
    NewWindowResponse response =
        wv->newWindowReqHandler(wv->ctx, FromCTemp(uri), &features, &created);
    if (response == NewWindowResponse::Create) {
        return created && created->webview ? GTK_WIDGET(created->webview)
                                           : nullptr;
    }
    if (response != NewWindowResponse::Allow) {
        return nullptr;
    }
    // Rust asks the opener's toplevel for its `gtk::Application` and opens
    // an `ApplicationWindow` in it, which panics when the toplevel is not an
    // application window — and in the X11 path it never is. A plain GTK
    // window is what that code means: a related view in a window of its own.
    GtkWidget* window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    DisableFeedbackSounds(window);
    gtk_window_set_title(GTK_WINDOW(window), uri);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), box);
    gtk_widget_show_all(window);
    WebViewAttributes defaults;
    WebView* related = NewGtk(box, &defaults, webview);
    if (!related) {
        gtk_widget_destroy(window);
        return nullptr;
    }
    VecAppend(wv->related, RelatedWebView{window, related});
    g_signal_connect(window, "destroy", Cb(OnRelatedWindowDestroy), wv);
    return GTK_WIDGET(related->webview);
}

// `InnerWebView::new_gtk`.
static WebView* NewGtk(GtkWidget* container, const WebViewAttributes* attrs,
                       WebKitWebView* relatedView) {
    WebView* wv = new WebView();
    WebViewHandlersSet(wv, attrs);
    wv->cancellable = g_cancellable_new();

    // A related view shares its opener's context, as WebKit requires.
    wv->context = relatedView ? webkit_web_view_get_context(relatedView)
                              : NewWebContext(attrs);
    if (relatedView) {
        g_object_ref(wv->context);
    }
    Str proxy = ProxyUriTemp(&attrs->proxyConfig);
    if (proxy.s) {
        WebKitWebsiteDataManager* manager =
            webkit_web_context_get_website_data_manager(wv->context);
        if (manager) {
            WebKitNetworkProxySettings* settings =
                webkit_network_proxy_settings_new(CStrTemp(proxy), nullptr);
            webkit_website_data_manager_set_network_proxy_settings(
                manager, WEBKIT_NETWORK_PROXY_MODE_CUSTOM, settings);
            webkit_network_proxy_settings_free(settings);
        }
    }
    // `with_extensions_path` is WebViewBuilderExtUnix's; the attribute is
    // shared with the Windows builder.
    if (len(attrs->extensionPath) > 0) {
        webkit_web_context_set_web_extensions_directory(
            wv->context, CStrTemp(attrs->extensionPath));
    }

    // `create_webview`.
    wv->manager = webkit_user_content_manager_new();
    WebKitWebsitePolicies* policies = nullptr;
    if (attrs->autoplay) {
        policies = webkit_website_policies_new_with_policies(
            "autoplay", WEBKIT_AUTOPLAY_ALLOW, nullptr);
    }
    GObject* object =
        relatedView
            ? (GObject*)g_object_new(
                  WEBKIT_TYPE_WEB_VIEW, "user-content-manager", wv->manager,
                  "is-controlled-by-automation", FALSE, "website-policies",
                  policies, "related-view", relatedView, nullptr)
            : (GObject*)g_object_new(
                  WEBKIT_TYPE_WEB_VIEW, "user-content-manager", wv->manager,
                  "is-controlled-by-automation", FALSE, "website-policies",
                  policies, "web-context", wv->context, nullptr);
    if (policies) {
        g_object_unref(policies);
    }
    wv->webview = WEBKIT_WEB_VIEW(object);
    g_object_ref_sink(wv->webview);

    if (attrs->transparent) {
        GdkRGBA clear = {0, 0, 0, 0};
        webkit_web_view_set_background_color(wv->webview, &clear);
    } else if (attrs->hasBackgroundColor) {
        // Rust hands the u8 channels to `gdk::RGBA::new` as they are, which
        // makes any non-zero channel a full one; GDK wants 0..1.
        GdkRGBA c = {
            attrs->backgroundColor.r / 255.0, attrs->backgroundColor.g / 255.0,
            attrs->backgroundColor.b / 255.0, attrs->backgroundColor.a / 255.0};
        webkit_web_view_set_background_color(wv->webview, &c);
    }

    SetWebviewSettings(wv, attrs);

    // `attach_handlers`.
    GObject* view = G_OBJECT(wv->webview);
    g_signal_connect(view, "close", Cb(OnClose), wv);
    gtk_widget_add_events(GTK_WIDGET(wv->webview),
                          GDK_BUTTON1_MOTION_MASK | GDK_BUTTON_PRESS_MASK);
    g_signal_connect(view, "button-press-event", Cb(OnButtonPress), wv);
    g_signal_connect(view, "button-release-event", Cb(OnButtonRelease), wv);
    if (wv->documentTitleChangedHandler) {
        g_signal_connect(view, "notify::title", Cb(OnTitle), wv);
    }
    g_signal_connect(view, "load-changed", Cb(OnLoadChanged), wv);
    if (wv->permissionHandler) {
        g_signal_connect(view, "permission-request", Cb(OnWryPermissionRequest),
                         wv);
    }
    if (wv->newWindowReqHandler) {
        g_signal_connect(view, "create", Cb(OnCreate), wv);
    }
    if (wv->navigationHandler) {
        g_signal_connect(view, "decide-policy", Cb(OnDecidePolicy), wv);
    }
    if (wv->downloadStartedHandler || wv->downloadCompletedHandler) {
        g_signal_connect(wv->context, "download-started", Cb(OnDownloadStarted),
                         wv);
    }

    // `attach_ipc_handler`: connect before registering, as WebKit says.
    g_signal_connect(wv->manager, "script-message-received::ipc",
                     Cb(OnScriptMessage), wv);
    webkit_user_content_manager_register_script_message_handler(wv->manager,
                                                                "ipc");

    if (wv->dragDropHandler) {
        g_signal_connect(view, "drag-data-received", Cb(OnDragDataReceived),
                         wv);
        g_signal_connect(view, "drag-motion", Cb(OnDragMotion), wv);
        g_signal_connect(view, "drag-drop", Cb(OnDragDrop), wv);
        g_signal_connect(view, "drag-leave", Cb(OnDragLeave), wv);
    }

    // `add_to_container`: always a GtkBox here.
    gtk_box_pack_start(GTK_BOX(container), GTK_WIDGET(wv->webview), TRUE, TRUE,
                       0);

    // `attach_inspector_handlers`.
    WebKitWebInspector* inspector = webkit_web_view_get_inspector(wv->webview);
    if (inspector) {
        g_signal_connect(inspector, "bring-to-front",
                         Cb(OnInspectorBringToFront), wv);
        g_signal_connect(inspector, "closed", Cb(OnInspectorClosed), wv);
    }

    // `attributes.id`, else the webview's address written out.
    wv->id =
        len(attrs->id) > 0
            ? StrDup(attrs->id)
            : StrDup(base::FormatTemp("%d", (long long)(intptr_t)wv->webview));
    g_object_set_data_full(G_OBJECT(wv->webview), kWebViewIdKey,
                           g_strdup(CStrTemp(wv->id)), g_free);

    AddUserScript(wv, Str(kIpcScript), true);
    for (int i = 0; i < attrs->initializationScriptCount; i++) {
        AddUserScript(wv, attrs->initializationScripts[i].script,
                      attrs->initializationScripts[i].forMainFrameOnly);
    }

    // Custom protocols, before the first navigation can ask for one. A
    // related view shares a context whose schemes are already registered.
    if (!relatedView) {
        RegisterProtocols(wv, attrs);
    }

    if (attrs->url.s) {
        if (attrs->headerCount > 0) {
            WebViewLoadUrlWithHeaders(wv, attrs->url, attrs->headers,
                                      attrs->headerCount);
        } else {
            webkit_web_view_load_uri(wv->webview, CStrTemp(attrs->url));
        }
    } else if (attrs->html.s) {
        webkit_web_view_load_html(wv->webview, CStrTemp(attrs->html), nullptr);
    }

    if (attrs->visible) {
        gtk_widget_show_all(GTK_WIDGET(wv->webview));
    }
    if (attrs->focused) {
        gtk_widget_grab_focus(GTK_WIDGET(wv->webview));
    }
    return wv;
}

// `dpi`'s `to_physical` / `to_logical` with an integer target, which rounds.
static int ToPhysical(double v, bool logical, double scale) {
    return (int)lround(logical ? v * scale : v);
}

static int ToLogical(double v, bool logical, double scale) {
    return (int)lround(logical ? v : v / scale);
}

static int ToDevice(double v, bool logical, double scale) {
    return (int)lround(logical ? v * scale : v);
}

// `create_container_x11_window`.
static ::Window CreateContainer(::Display* xdpy, ::Window parent,
                                const WebViewAttributes* attrs, bool asChild) {
    int x = 0;
    int y = 0;
    int w = 1;
    int h = 1;
    if (asChild) {
        XWindowAttributes pa = {};
        XGetWindowAttributes(xdpy, parent, &pa);
        double scale = pa.screen ? ScaleFactorFromScreen(pa.screen->width,
                                                         pa.screen->mwidth)
                                 : 1.0;
        if (attrs->hasBounds) {
            const Rect& b = attrs->bounds;
            x = ToPhysical(b.position.x, b.position.logical, scale);
            y = ToPhysical(b.position.y, b.position.logical, scale);
            w = ToPhysical(b.size.width, b.size.logical, scale);
            h = ToPhysical(b.size.height, b.size.logical, scale);
        }
    } else {
        // Not Rust's: the parent itself would be wrapped (see the top of the
        // file), so the container fills it instead.
        XWindowAttributes pa = {};
        XGetWindowAttributes(xdpy, parent, &pa);
        w = pa.width;
        h = pa.height;
    }
    // Rust's `unwrap_or((1, 1))` keeps X from a zero size only when there are
    // no bounds; gpui-wry asks for an empty box first, and X answers a zero
    // width with BadValue, so every size is at least one pixel.
    w = std::max(w, 1);
    h = std::max(h, 1);
    ::Window window = XCreateSimpleWindow(xdpy, parent, x, y, (unsigned)w,
                                          (unsigned)h, 0, 0, 0);
    if (attrs->visible) {
        XMapWindow(xdpy, window);
    }
    return window;
}

// The embedder's half of XEmbed: GtkPlug marks itself mapped and waits for
// the embedder to map it, and is as big as the embedder makes it.
static void PlaceMappedPlug(WebView* wv) {
    ::Window plug = PlugXid(wv);
    if (!plug) {
        return;
    }
    XWindowAttributes ca = {};
    XTrap trap(wv->display);
    if (!XGetWindowAttributes(wv->xdisplay, wv->x11Document, &ca)) {
        return;
    }
    XMoveResizeWindow(wv->xdisplay, plug, 0, 0, (unsigned)std::max(ca.width, 1),
                      (unsigned)std::max(ca.height, 1));
    XMapWindow(wv->xdisplay, plug);
    XFlush(wv->xdisplay);
}

static void ResizeClippedContainer(WebView* wv, int x, int y, int w, int h,
                                   int vx, int vy, int vw, int vh) {
    w = std::max(w, 1);
    h = std::max(h, 1);
    {
        XTrap trap(wv->display);
        XMoveResizeWindow(wv->xdisplay, wv->x11Window, vx, vy,
                          (unsigned)std::max(vw, 1), (unsigned)std::max(vh, 1));
        if (wv->x11Document != wv->x11Window) {
            XMoveResizeWindow(wv->xdisplay, wv->x11Document, x - vx, y - vy,
                              (unsigned)w, (unsigned)h);
        }
        ::Window plug = PlugXid(wv);
        if (plug) {
            XMoveResizeWindow(wv->xdisplay, plug, 0, 0, (unsigned)w,
                              (unsigned)h);
        }
        XFlush(wv->xdisplay);
    }
    // `window.resize` and `size_allocate`, as Rust's set_bounds does.
    GtkWidget* page = GTK_WIDGET(wv->webview);
    int scale = std::max(1, gtk_widget_get_scale_factor(page));
    int logicalW = std::max(ToLogical(w, false, scale), 1);
    int logicalH = std::max(ToLogical(h, false, scale), 1);
    gtk_window_resize(GTK_WINDOW(wv->gtkWindow), logicalW, logicalH);
    GtkAllocation a = {0, 0, logicalW, logicalH};
    gtk_widget_size_allocate(wv->gtkWindow, &a);
    if (!gtk_widget_get_visible(wv->gtkWindow)) {
        // GTK skips allocation for the hidden plug. Allocate the page in
        // logical pixels so WebKit can lay it out before the plug maps.
        gtk_widget_show(page);
        gtk_widget_size_allocate(page, &a);
    }
}

static void ResizeContainer(WebView* wv, int x, int y, int w, int h) {
    ResizeClippedContainer(wv, x, y, w, h, x, y, w, h);
}

// A webview that is not a child follows its parent's size.
static WebView* gX11Views = nullptr;

static GdkFilterReturn ParentFilter(GdkXEvent* xevent, GdkEvent*,
                                    gpointer data) {
    WebView* wv = (WebView*)data;
    XEvent* ev = (XEvent*)xevent;
    if (ev->type == ConfigureNotify && ev->xconfigure
                                               .window == wv->parentWindow) {
        ResizeContainer(wv, 0, 0, ev->xconfigure.width, ev->xconfigure.height);
    }
    return GDK_FILTER_CONTINUE;
}

WebView* WebViewNew(void* parentWindow, const WebViewAttributes* attrs,
                    bool asChild) {
    if (!attrs) {
        return nullptr;
    }
    ::Window parent = (::Window)(uintptr_t)parentWindow;
    if (!parent) {
        // `Error::UnsupportedWindowHandle`.
        WebViewSetLastError("a webview needs an X11 window to go in");
        logf("wry: a webview needs an X11 window to go in\n");
        return nullptr;
    }
    if (!EnsureGtk()) {
        return nullptr;
    }
    GdkDisplay* display = gdk_display_get_default();
    ::Display* xdpy = XDisplayOf(display);

    ::Window container = CreateContainer(xdpy, parent, attrs, asChild);
    if (!container) {
        WebViewSetLastError("could not make the webview's X11 window");
        logf("wry: could not make the webview's X11 window\n");
        return nullptr;
    }
    // `create_gtk_window`, as a plug (see the top of the file).
    ::Window document = container;
    if (asChild) {
        XWindowAttributes frame = {};
        XGetWindowAttributes(xdpy, container, &frame);
        document = XCreateSimpleWindow(
            xdpy, container, 0, 0, (unsigned)std::max(frame.width, 1),
            (unsigned)std::max(frame.height, 1), 0, 0, 0);
        XMapWindow(xdpy, document);
    }
    GtkWidget* plug = gtk_plug_new_for_display(display, document);
    DisableFeedbackSounds(plug);
    GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(plug), vbox);

    WebView* wv = NewGtk(vbox, attrs, nullptr);
    // "If the webview starts as hidden, we will need about 3 calls to
    // `webview.set_visible` with alternating value. Calling
    // gtk_window.show_all() then hiding it again seems to fix the issue."
    gtk_widget_show_all(plug);
    wv->display = display;
    wv->xdisplay = xdpy;
    wv->x11Window = container;
    wv->x11Document = document;
    wv->parentWindow = parent;
    wv->gtkWindow = plug;
    wv->isChild = asChild;
    // Set before the hide below: WebViewSetVisible unmaps the X window and
    // hides the plug only for a webview that knows it has them.
    wv->hasX11 = true;
    g_signal_connect(plug, "key-press-event", Cb(OnPageKey), wv);
    g_signal_connect(plug, "key-release-event", Cb(OnPageKey), wv);
    wv->nextX11 = gX11Views;
    gX11Views = wv;
    PlaceMappedPlug(wv);
    if (!attrs->visible) {
        WebViewSetVisible(wv, false);
    }
    WebViewSetLastError(nullptr);
    if (!asChild) {
        XTrap trap(display);
        XSelectInput(xdpy, parent, StructureNotifyMask);
        gdk_window_add_filter(nullptr, ParentFilter, wv);
        wv->followsParent = true;
    }
    return wv;
}

void WebViewDetachX11Children(void* parentWindow) {
    ::Window parent = (::Window)(uintptr_t)parentWindow;
    for (WebView* view = gX11Views; view; view = view->nextX11) {
        if (view->parentWindow != parent) {
            continue;
        }
        if (view->followsParent) {
            gdk_window_remove_filter(nullptr, ParentFilter, view);
            view->followsParent = false;
        }
        XTrap trap(view->display);
        ::Window root = XDefaultRootWindow(view->xdisplay);
        XUnmapWindow(view->xdisplay, view->x11Window);
        XReparentWindow(view->xdisplay, view->x11Window, root, 0, 0);
        // Wait for GDK's X11 connection before the host destroys the parent
        // on its own connection.
        gdk_display_sync(view->display);
        view->parentWindow = root;
    }
}

static void FreeInner(WebView* wv) {
    if (!wv) {
        return;
    }
    if (wv->hasX11) {
        WebView** entry = &gX11Views;
        while (*entry && *entry != wv) {
            entry = &(*entry)->nextX11;
        }
        if (*entry) {
            *entry = wv->nextX11;
        }
    }
    g_cancellable_cancel(wv->cancellable);
    if (wv->followsParent) {
        gdk_window_remove_filter(nullptr, ParentFilter, wv);
    }
    while (len(wv->related) > 0) {
        FreeRelated(wv, len(wv->related) - 1, true);
    }
    while (len(wv->downloads) > 0) {
        ForgetDownload(wv->downloads[len(wv->downloads) - 1]);
    }
    if (wv->dragLeaveIdle) {
        g_source_remove(wv->dragLeaveIdle);
        wv->dragLeaveIdle = 0;
    }
    // Every handler that names this struct goes before the objects do, since
    // WebKit may still have a callback queued for them.
    g_signal_handlers_disconnect_by_data(wv->webview, wv);
    g_signal_handlers_disconnect_by_data(wv->manager, wv);
    g_signal_handlers_disconnect_by_data(wv->context, wv);
    WebKitWebInspector* inspector = webkit_web_view_get_inspector(wv->webview);
    if (inspector) {
        g_signal_handlers_disconnect_by_data(inspector, wv);
    }
    // `impl Drop for InnerWebView`, then `impl Drop for X11Data`: the
    // webview, the X11 window, the GTK window — the plug first here, since
    // it lives inside the X11 window rather than wrapping it.
    gtk_widget_destroy(GTK_WIDGET(wv->webview));
    if (wv->hasX11) {
        gtk_widget_destroy(wv->gtkWindow);
        if (wv->clipWindow) g_object_unref(wv->clipWindow);
        XTrap trap(wv->display);
        XDestroyWindow(wv->xdisplay, wv->x11Window);
        XFlush(wv->xdisplay);
    }
    g_object_unref(wv->webview);
    g_object_unref(wv->manager);
    g_object_unref(wv->context);
    g_object_unref(wv->cancellable);
    StrVecFree(&wv->pendingScripts);
    StrVecFree(&wv->dragPaths);
    VecReset(wv->related);
    VecReset(wv->downloads);
    StrFree(wv->id);
    delete wv;
}

static void FreeRelated(WebView* wv, int index, bool destroyWindow) {
    RelatedWebView r = wv->related[index];
    wv->related.els[index] = wv->related.els[len(wv->related) - 1];
    wv->related.len--;
    g_signal_handlers_disconnect_by_data(r.window, wv);
    FreeInner(r.webview);
    if (destroyWindow) {
        gtk_widget_destroy(r.window);
    }
}

void WebViewFree(WebView* wv) {
    FreeInner(wv);
}

// ─── the public API ──────────────────────────────────────────────────────

Str WebViewId(WebView* wv) {
    return wv ? wv->id : Str();
}

bool WebViewEval(WebView* wv, Str js) {
    return WebViewEvalWithCallback(wv, js, nullptr, nullptr);
}

bool WebViewEvalWithCallback(WebView* wv, Str js, void* ctx,
                             void (*callback)(void* ctx, Str result)) {
    if (!wv) {
        return false;
    }
    if (wv->pendingOpen) {
        // As in Rust, a held script runs without its callback.
        VecAppend(wv->pendingScripts, StrDup(js));
        return true;
    }
    RunJavascript(wv, js, ctx, callback);
    return true;
}

Str WebViewUrlTemp(WebView* wv) {
    return wv ? UriTemp(wv->webview) : Str();
}

bool WebViewLoadUrl(WebView* wv, Str url) {
    if (!wv) {
        return false;
    }
    webkit_web_view_load_uri(wv->webview, CStrTemp(url));
    return true;
}

bool WebViewLoadUrlWithHeaders(WebView* wv, Str url, const Header* headers,
                               int headerCount) {
    if (!wv) {
        return false;
    }
    WebKitURIRequest* request = webkit_uri_request_new(CStrTemp(url));
    SoupMessageHeaders* h = webkit_uri_request_get_http_headers(request);
    if (h) {
        for (int i = 0; i < headerCount; i++) {
            soup_message_headers_append(h, CStrTemp(headers[i].name),
                                        CStrTemp(headers[i].value));
        }
    }
    webkit_web_view_load_request(wv->webview, request);
    g_object_unref(request);
    return true;
}

bool WebViewLoadHtml(WebView* wv, Str html) {
    if (!wv) {
        return false;
    }
    webkit_web_view_load_html(wv->webview, CStrTemp(html), nullptr);
    return true;
}

bool WebViewReload(WebView* wv) {
    if (!wv) {
        return false;
    }
    webkit_web_view_reload(wv->webview);
    return true;
}

bool WebViewGoBack(WebView* wv) {
    if (!wv) return false;
    webkit_web_view_go_back(wv->webview);
    return true;
}

bool WebViewGoForward(WebView* wv) {
    if (!wv) return false;
    webkit_web_view_go_forward(wv->webview);
    return true;
}

bool WebViewCanGoBack(WebView* wv, bool* out) {
    if (!wv || !out) return false;
    *out = webkit_web_view_can_go_back(wv->webview) != 0;
    return true;
}

bool WebViewCanGoForward(WebView* wv, bool* out) {
    if (!wv || !out) return false;
    *out = webkit_web_view_can_go_forward(wv->webview) != 0;
    return true;
}

bool WebViewBounds(WebView* wv, Rect* out) {
    if (!wv || !out) {
        return false;
    }
    *out = Rect{};
    if (wv->hasX11) {
        XWindowAttributes a = {};
        XTrap trap(wv->display);
        if (XGetWindowAttributes(wv->xdisplay, wv->x11Window, &a)) {
            if (wv->x11Document != wv->x11Window) {
                XWindowAttributes child = {};
                if (XGetWindowAttributes(wv->xdisplay, wv->x11Document,
                                         &child)) {
                    a.x += child.x;
                    a.y += child.y;
                    a.width = child.width;
                    a.height = child.height;
                }
            }
            out->position = PhysicalPosition(a.x, a.y);
            out->size = PhysicalSize(a.width, a.height);
        }
        return true;
    }
    GtkAllocation a = {};
    gtk_widget_get_allocation(GTK_WIDGET(wv->webview), &a);
    out->size = LogicalSize(a.width, a.height);
    return true;
}

bool WebViewSetBounds(WebView* wv, Rect bounds) {
    return WebViewSetClippedBounds(wv, bounds, bounds);
}

bool WebViewSetClippedBounds(WebView* wv, Rect bounds, Rect visible) {
    if (!wv) {
        return false;
    }
    double scale = gtk_widget_get_scale_factor(GTK_WIDGET(wv->webview));
    if (wv->hasX11 && !wv->followsParent) {
        // GPUI supplies the parent's device bounds. A raw wry caller can
        // still pass logical GTK coordinates.
        int x = ToDevice(bounds.position.x, bounds.position.logical, scale);
        int y = ToDevice(bounds.position.y, bounds.position.logical, scale);
        int w = ToDevice(bounds.size.width, bounds.size.logical, scale);
        int h = ToDevice(bounds.size.height, bounds.size.logical, scale);
        int vx = ToDevice(visible.position.x, visible.position.logical, scale);
        int vy = ToDevice(visible.position.y, visible.position.logical, scale);
        int vw = ToDevice(visible.size.width, visible.size.logical, scale);
        int vh = ToDevice(visible.size.height, visible.size.logical, scale);
        ResizeClippedContainer(wv, x, y, w, h, vx, vy, vw, vh);
    }
    return true;
}

static bool LinuxWebViewSetRegion(WebView* wv, const Rect* pieces, int count,
                                  bool clipDrawing) {
    if (!wv || !wv->hasX11 || !wv->isChild) return false;
    bool inputShapes = gdk_display_supports_input_shapes(wv->display);
    bool drawingShapes = gdk_display_supports_shapes(wv->display);
    if (!clipDrawing && !inputShapes) return false;
    if (clipDrawing && pieces && !drawingShapes) return false;
#if defined(GPUI_HAVE_X11_SHAPE)
    // Shape the X11 window directly. GDK rounds foreign window regions
    // to GTK's logical pixels, which can shift an overlay edge.
    Vec<XRectangle> rectangles;
    double scale = gtk_widget_get_scale_factor(GTK_WIDGET(wv->webview));
    for (int i = 0; pieces && i < count; i++) {
        const Rect& part = pieces[i];
        double x = part.position.x * (part.position.logical ? scale : 1);
        double y = part.position.y * (part.position.logical ? scale : 1);
        int left = (int)lround(x);
        int top = (int)lround(y);
        int right =
            (int)lround(x + part.size.width * (part.size.logical ? scale : 1));
        int bottom =
            (int)lround(y + part.size.height * (part.size.logical ? scale : 1));
        if (right <= left || bottom <= top) continue;
        XRectangle rect{(short)left, (short)top, (unsigned short)(right - left),
                        (unsigned short)(bottom - top)};
        if (!VecAppend(rectangles, rect)) return false;
    }
    XTrap trap(wv->display);
    auto setShape = [&](int kind, bool shaped) {
        if (shaped) {
            XShapeCombineRectangles(wv->xdisplay, wv->x11Window, kind, 0, 0,
                                    rectangles.els, len(rectangles), ShapeSet,
                                    Unsorted);
        } else {
            XShapeCombineMask(wv->xdisplay, wv->x11Window, kind, 0, 0, None,
                              ShapeSet);
        }
    };
    if (drawingShapes) setShape(ShapeBounding, clipDrawing && pieces);
    if (inputShapes) setShape(ShapeInput, pieces != nullptr);
#else
    if (!wv->clipWindow && pieces) {
        wv->clipWindow =
            gdk_x11_window_foreign_new_for_display(wv->display, wv->x11Window);
        if (!wv->clipWindow) return false;
    }
    if (!wv->clipWindow) return true;
    cairo_region_t* region = pieces ? cairo_region_create() : nullptr;
    double scale = gdk_window_get_scale_factor(wv->clipWindow);
    for (int i = 0; i < count; i++) {
        const Rect& part = pieces[i];
        int x = ToLogical(part.position.x, part.position.logical, scale);
        int y = ToLogical(part.position.y, part.position.logical, scale);
        int w = ToLogical(part.size.width, part.size.logical, scale);
        int h = ToLogical(part.size.height, part.size.logical, scale);
        const cairo_rectangle_int_t rect = {x, y, w, h};
        cairo_region_union_rectangle(region, &rect);
    }
    gdk_window_shape_combine_region(wv->clipWindow,
                                    clipDrawing ? region : nullptr, 0, 0);
    if (inputShapes) {
        gdk_window_input_shape_combine_region(wv->clipWindow, region, 0, 0);
    }
    if (region) cairo_region_destroy(region);
#endif
    XFlush(wv->xdisplay);
    return true;
}

bool WebViewSetVisibleRegion(WebView* wv, const Rect* pieces, int count) {
    return LinuxWebViewSetRegion(wv, pieces, count, true);
}

#if GPUI_WRY_INPUT_REGION
bool WebViewSetInputRegion(WebView* wv, const Rect* pieces, int count) {
    return LinuxWebViewSetRegion(wv, pieces, count, false);
}
#endif

struct WebKitSnapshot {
    void* user;
    WebViewSnapshotFn complete;
};

void WebViewSnapshot(WebView* wv, void* user, WebViewSnapshotFn complete) {
    if (!wv || !wv->webview) {
        complete(user, nullptr, 0);
        return;
    }
    GdkRGBA bg = {};
    webkit_web_view_get_background_color(wv->webview, &bg);
    auto options = bg.alpha < 1.
                       ? WEBKIT_SNAPSHOT_OPTIONS_TRANSPARENT_BACKGROUND
                       : WEBKIT_SNAPSHOT_OPTIONS_NONE;
    auto* snapshot = new WebKitSnapshot{user, complete};
    webkit_web_view_get_snapshot(
        wv->webview, WEBKIT_SNAPSHOT_REGION_VISIBLE, options, wv->cancellable,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* request = static_cast<WebKitSnapshot*>(data);
            cairo_surface_t* surface = webkit_web_view_get_snapshot_finish(
                WEBKIT_WEB_VIEW(source), result, nullptr);
            base::StrBuilder png;
            bool ok =
                surface &&
                cairo_surface_write_to_png_stream(
                    surface,
                    [](void* target, const unsigned char* bytes,
                       unsigned int count) -> cairo_status_t {
                        auto* out = static_cast<base::StrBuilder*>(target);
                        return count <= INT_MAX &&
                                       out->Append(
                                           Str((const char*)bytes, (int)count))
                                   ? CAIRO_STATUS_SUCCESS
                                   : CAIRO_STATUS_WRITE_ERROR;
                    },
                    &png) == CAIRO_STATUS_SUCCESS;
            if (surface) cairo_surface_destroy(surface);
            request->complete(request->user,
                              ok ? (const uint8_t*)png.els : nullptr,
                              ok ? len(png) : 0);
            delete request;
        },
        snapshot);
}

bool WebViewSetVisible(WebView* wv, bool visible) {
    if (!wv) {
        return false;
    }
    // `set_visible_x11`, the webview, then `set_visible_gtk`.
    if (wv->hasX11 && wv->isChild) {
        XTrap trap(wv->display);
        if (visible) {
            XMapWindow(wv->xdisplay, wv->x11Window);
        } else {
            XUnmapWindow(wv->xdisplay, wv->x11Window);
        }
    }
    if (visible) {
        gtk_widget_show_all(GTK_WIDGET(wv->webview));
    } else {
        gtk_widget_hide(GTK_WIDGET(wv->webview));
    }
    if (wv->hasX11 && wv->isChild) {
        if (visible) {
            gtk_widget_show_all(wv->gtkWindow);
            PlaceMappedPlug(wv);
        } else {
            gtk_widget_hide(wv->gtkWindow);
        }
    }
    return true;
}

bool WebViewFocus(WebView* wv) {
    if (!wv) {
        return false;
    }
    gtk_widget_grab_focus(GTK_WIDGET(wv->webview));
    // Transfer the keyboard from the host or any of its native children.
    if (wv->hasX11) {
        ::Window focus = XInputFocus(wv);
        if (focus != PlugXid(wv) && XFocusWithinHost(wv, focus)) {
            GiveXFocus(wv, CurrentTime);
        }
    }
    return true;
}

bool WebViewFocusParent(WebView* wv) {
    if (!wv) {
        return false;
    }
    // Rust focuses the webview's own GDK parent window, which in the X11
    // path is its GTK window; the window that should have the keyboard back
    // is the gpui one.
    if (wv->hasX11 && OwnsXFocus(wv)) {
        XTrap trap(wv->display);
        XSetInputFocus(wv->xdisplay, wv->parentWindow, RevertToParent,
                       CurrentTime);
        XFlush(wv->xdisplay);
    }
    return true;
}

bool WebViewZoom(WebView* wv, double scaleFactor) {
    if (!wv) {
        return false;
    }
    webkit_web_view_set_zoom_level(wv->webview, scaleFactor);
    return true;
}

bool WebViewSetUserZoom(WebView* wv, double zoom) {
    if (!wv || !(zoom > 0)) {
        return false;
    }
    wv->userZoom = zoom;
    return WebViewMatchPageScale(wv, wv->matchedScale);
}

bool WebViewMatchPageScale(WebView* wv, float gpuiScale) {
    if (!wv || !wv->webview) {
        return false;
    }
    int gdk = gtk_widget_get_scale_factor(GTK_WIDGET(wv->webview));
    if (gdk < 1) {
        gdk = 1;
    }
    if (gpuiScale <= 0) {
        gpuiScale = 1;
    }
    wv->matchedScale = gpuiScale;
    // `match_scale_factor`: GPUI's scale over GDK's integer one, times the
    // page zoom the application asked for.
    return WebViewZoom(wv, (double)gpuiScale / (double)gdk * wv->userZoom);
}

void WebViewSetPageClick(WebView* wv, WebViewPageClick fn, void* user) {
    if (!wv) {
        return;
    }
    wv->pageClick = fn;
    wv->pageClickUser = user;
}

bool WebViewSetBackgroundColor(WebView* wv, Rgba color) {
    if (!wv) {
        return false;
    }
    GdkRGBA c = {color.r / 255.0, color.g / 255.0, color.b / 255.0,
                 color.a / 255.0};
    webkit_web_view_set_background_color(wv->webview, &c);
    return true;
}

// GTK 3 does not read prefer-dark from the desktop, so WebKitGTK would
// otherwise answer `prefers-color-scheme: light` for every page. The setting
// is process-wide: every webview in the application follows it. `Auto` and
// `Light` clear it, which is what Rust's `matches!(theme, Dark)` does.
bool WebViewSetTheme(WebView*, Theme theme) {
    GtkSettings* settings = gtk_settings_get_default();
    if (settings) {
        g_object_set(settings, "gtk-application-prefer-dark-theme",
                     theme == Theme::Dark, nullptr);
    }
    return true;
}
bool WebViewSetMemoryUsageLevel(WebView*, MemoryUsageLevel) {
    return false;
}
bool WebViewSetTrafficLightInset(WebView*, Position) {
    return false;
}

// `WebViewExtUnix::reparent` takes a GTK container, which nothing here has.
// What the one caller means is moving the view to another X11 window, and
// that is the container's to do.
bool WebViewReparent(WebView* wv, void* parentWindow) {
    ::Window parent = (::Window)(uintptr_t)parentWindow;
    if (!wv || !wv->hasX11 || !parent || wv->followsParent) {
        return false;
    }
    XTrap trap(wv->display);
    XReparentWindow(wv->xdisplay, wv->x11Window, parent, 0, 0);
    XFlush(wv->xdisplay);
    wv->parentWindow = parent;
    return true;
}

bool WebViewPrint(WebView* wv) {
    if (!wv) {
        return false;
    }
    WebKitPrintOperation* op = webkit_print_operation_new(wv->webview);
    webkit_print_operation_run_dialog(op, nullptr);
    g_object_unref(op);
    return true;
}

bool WebViewClearAllBrowsingData(WebView* wv) {
    if (!wv) {
        return false;
    }
    WebKitWebsiteDataManager* manager =
        webkit_web_context_get_website_data_manager(wv->context);
    if (manager) {
        webkit_website_data_manager_clear(manager, WEBKIT_WEBSITE_DATA_ALL, 0,
                                          nullptr, nullptr, nullptr);
    }
    return true;
}

// ─── cookies ─────────────────────────────────────────────────────────────

static WebKitCookieManager* CookieManagerOf(WebView* wv) {
    WebKitWebsiteDataManager* data =
        wv ? webkit_web_view_get_website_data_manager(wv->webview) : nullptr;
    return data ? webkit_website_data_manager_get_cookie_manager(data)
                : nullptr;
}

// `cookie_from_soup_cookie`.
static Cookie CookieFromSoup(SoupCookie* c) {
    Cookie out;
    out.name = StrDup(Str(soup_cookie_get_name(c)));
    out.value = StrDup(Str(soup_cookie_get_value(c)));
    const char* domain = soup_cookie_get_domain(c);
    const char* path = soup_cookie_get_path(c);
    out.domain = domain ? StrDup(Str(domain)) : Str();
    out.path = path ? StrDup(Str(path)) : Str();
    out.hasHttpOnly = true;
    out.httpOnly = soup_cookie_get_http_only(c);
    out.hasSecure = true;
    out.secure = soup_cookie_get_secure(c);
    out.hasSameSite = true;
    SoupSameSitePolicy policy = soup_cookie_get_same_site_policy(c);
    out.sameSite =
        policy == SOUP_SAME_SITE_POLICY_LAX
            ? CookieSameSite::Lax
            : (policy == SOUP_SAME_SITE_POLICY_STRICT ? CookieSameSite::Strict
                                                      : kSameSiteNone);
    GDateTime* expires = soup_cookie_get_expires(c);
    if (expires) {
        out.session = false;
        // `OffsetDateTime::from_unix_timestamp(..).ok()`: a time outside
        // the `time` crate's range leaves the expiry unset.
        int64_t t = g_date_time_to_unix(expires);
        if (t >= -377705116800LL && t <= 253402300799LL) {
            out.hasExpires = true;
            out.expiresUnixSeconds = t;
        }
    }
    return out;
}

// `cookie_into_soup_cookie`.
static SoupCookie* CookieToSoup(const Cookie* c) {
    SoupCookie* out = soup_cookie_new(
        CStrTemp(c->name), CStrTemp(c->value), CStrTemp(c->domain),
        CStrTemp(c->path), c->hasMaxAge ? (int)c->maxAgeSeconds : -1);
    if (c->hasExpires) {
        GDateTime* dt = g_date_time_new_from_unix_utc(c->expiresUnixSeconds);
        if (dt) {
            soup_cookie_set_expires(out, dt);
            g_date_time_unref(dt);
        }
    }
    if (c->hasHttpOnly) {
        soup_cookie_set_http_only(out, c->httpOnly);
    }
    if (c->hasSameSite) {
        soup_cookie_set_same_site_policy(
            out, c->sameSite == CookieSameSite::Lax
                     ? SOUP_SAME_SITE_POLICY_LAX
                     : (c->sameSite == CookieSameSite::Strict
                            ? SOUP_SAME_SITE_POLICY_STRICT
                            : SOUP_SAME_SITE_POLICY_NONE));
    }
    if (c->hasSecure) {
        soup_cookie_set_secure(out, c->secure);
    }
    return out;
}

struct CookieWait {
    bool done = false;
    bool ok = false;
    GList* cookies = nullptr;
    bool all = false;
};

static void OnCookies(GObject* source, GAsyncResult* result, gpointer data) {
    CookieWait* wait = (CookieWait*)data;
    GError* error = nullptr;
#if WEBKIT_CHECK_VERSION(2, 42, 0)
    if (wait->all) {
        wait->cookies = webkit_cookie_manager_get_all_cookies_finish(
            WEBKIT_COOKIE_MANAGER(source), result, &error);
    } else
#endif
    {
        wait->cookies = webkit_cookie_manager_get_cookies_finish(
            WEBKIT_COOKIE_MANAGER(source), result, &error);
    }
    wait->ok = error == nullptr;
    if (error) {
        g_error_free(error);
    }
    wait->done = true;
}

static bool CookiesInner(WebView* wv, const char* uri, Vec<Cookie>* out) {
    if (!out) {
        return false;
    }
    CookieListFree(out);
    WebKitCookieManager* manager = CookieManagerOf(wv);
    if (!manager) {
        return false;
    }
    CookieWait wait;
    if (uri) {
        webkit_cookie_manager_get_cookies(manager, uri, nullptr, OnCookies,
                                          &wait);
    } else {
#if WEBKIT_CHECK_VERSION(2, 42, 0)
        wait.all = webkit_cookie_manager_get_all_cookies &&
                   webkit_cookie_manager_get_all_cookies_finish;
#endif
        if (!wait.all) {
            logf("wry: listing every cookie needs WebKitGTK 2.42\n");
            return false;
        }
#if WEBKIT_CHECK_VERSION(2, 42, 0)
        webkit_cookie_manager_get_all_cookies(manager, nullptr, OnCookies,
                                              &wait);
#endif
    }
    PumpUntil(&wait.done);
    for (GList* l = wait.cookies; l; l = l->next) {
        VecAppend(*out, CookieFromSoup((SoupCookie*)l->data));
    }
    g_list_free_full(wait.cookies, (GDestroyNotify)soup_cookie_free);
    return wait.ok;
}

bool WebViewCookies(WebView* wv, Vec<Cookie>* out) {
    return CookiesInner(wv, nullptr, out);
}

bool WebViewCookiesForUrl(WebView* wv, Str url, Vec<Cookie>* out) {
    return CookiesInner(wv, CStrTemp(url), out);
}

struct CookieChange {
    bool done = false;
    bool ok = false;
    bool add = true;
};

static void OnCookieChanged(GObject* source, GAsyncResult* result,
                            gpointer data) {
    CookieChange* change = (CookieChange*)data;
    GError* error = nullptr;
    gboolean ok = change->add
                      ? webkit_cookie_manager_add_cookie_finish(
                            WEBKIT_COOKIE_MANAGER(source), result, &error)
                      : webkit_cookie_manager_delete_cookie_finish(
                            WEBKIT_COOKIE_MANAGER(source), result, &error);
    change->ok = ok && !error;
    if (error) {
        g_error_free(error);
    }
    change->done = true;
}

static bool ChangeCookie(WebView* wv, const Cookie* cookie, bool add) {
    WebKitCookieManager* manager = CookieManagerOf(wv);
    if (!manager || !cookie) {
        return false;
    }
    SoupCookie* soup = CookieToSoup(cookie);
    CookieChange change;
    change.add = add;
    if (add) {
        webkit_cookie_manager_add_cookie(manager, soup, nullptr,
                                         OnCookieChanged, &change);
    } else {
        webkit_cookie_manager_delete_cookie(manager, soup, nullptr,
                                            OnCookieChanged, &change);
    }
    PumpUntil(&change.done);
    soup_cookie_free(soup);
    return change.ok;
}

bool WebViewSetCookie(WebView* wv, const Cookie* cookie) {
    return ChangeCookie(wv, cookie, true);
}

bool WebViewDeleteCookie(WebView* wv, const Cookie* cookie) {
    return ChangeCookie(wv, cookie, false);
}

// ─── devtools ────────────────────────────────────────────────────────────

void WebViewOpenDevtools(WebView* wv) {
    WebKitWebInspector* inspector =
        wv ? webkit_web_view_get_inspector(wv->webview) : nullptr;
    if (inspector) {
        webkit_web_inspector_show(inspector);
        // `bring-to-front` is not received in this case.
        wv->inspectorOpen = true;
    }
}

void WebViewCloseDevtools(WebView* wv) {
    WebKitWebInspector* inspector =
        wv ? webkit_web_view_get_inspector(wv->webview) : nullptr;
    if (inspector) {
        webkit_web_inspector_close(inspector);
    }
}

bool WebViewIsDevtoolsOpen(WebView* wv) {
    return wv && wv->inspectorOpen;
}

// ─── the runtime ─────────────────────────────────────────────────────────

Str WebViewVersionTemp() {
    if (!LoadWebKit()) {
        return {};
    }
    return base::FormatTemp("%d.%d.%d", (int)webkit_get_major_version(),
                            (int)webkit_get_minor_version(),
                            (int)webkit_get_micro_version());
}

// Asked to decide what to show, often and before any webview is wanted, so it
// loads nothing where it can tell without. Once a webview was tried, the
// answer is whether that worked.
bool WebViewAvailable() {
    if (gGtkTried) {
        return gGtkOk;
    }
    if (gWebKitTried) {
        return gWebKitOk;
    }
    if (WebKitIsInstalled()) {
        return true;
    }
    // Installed somewhere only the loader knows (LD_LIBRARY_PATH, NixOS)?
    // Asked once; one installed later in a usual place is seen above.
    static bool asked = false;
    static bool found = false;
    if (!asked) {
        asked = true;
        void* lib = dlopen(kWebKitLib, RTLD_LAZY | RTLD_LOCAL | RTLD_NODELETE);
        found = lib != nullptr;
    }
    return found;
}

} // namespace wry

#pragma GCC diagnostic pop

#endif // GPUI_HAVE_WEBKITGTK
