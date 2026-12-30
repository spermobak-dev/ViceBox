using System.Collections.Generic;

namespace ViceBoxLauncher.Services;

public class LocalizationService
{
    public string CurrentLang { get; private set; } = "ru";

    private static readonly Dictionary<string, (string Ru, string En)> Strings = new()
    {
        ["app_title"] = ("ViceBox", "ViceBox"),
        ["hero_empty"] = ("Консоль ViceBox", "ViceBox Console"),

        // Top nav & status
        ["mod_switch_title"] = ("Мод", "Mod"),
        ["mod_enabled"] = ("Мод включён", "Mod enabled"),
        ["mod_disabled"] = ("Мод отключён", "Mod disabled"),
        ["mod_not_installed"] = ("Мод не установлен", "Not installed"),
        ["mod_no_vodka"] = ("Выберите папку раннера", "Select runner folder"),
        ["mod_no_vise"] = ("Требуется VISE", "VISE required"),

        ["nav_overview"] = ("Обзор", "Overview"),
        ["nav_games"] = ("Игры", "Games"),
        ["nav_settings"] = ("Настройки", "Settings"),

        ["vodka_running"] = ("{0} запущен", "{0} running"),
        ["vodka_stopped"] = ("{0} не запущен", "{0} not running"),
        ["btn_uninstall"] = ("Удалить мод из GTA VI", "Uninstall mod from GTA VI"),

        // Overview tab
        ["sec_vodka_title"] = ("Папка раннера GTA VI", "GTA VI runner folder"),
        ["sec_vodka_desc"] = ("Папка VODKA, Vodka Continued, TEQUILA или LARP с установленным VISE.", "Folder for VODKA, Vodka Continued, TEQUILA, or LARP with VISE installed."),
        ["btn_browse"] = ("Обзор", "Browse"),
        ["btn_autodetect"] = ("Найти", "Auto"),
        ["badge_vodka_ok"] = ("Раннер: {0}", "Runner: {0}"),
        ["badge_vodka_miss"] = ("Раннер не найден", "Runner not found"),
        ["badge_vise_ok"] = ("VISE {0}", "VISE {0}"),
        ["badge_vise_ok_plain"] = ("VISE установлен", "VISE installed"),
        ["badge_vise_miss"] = ("VISE не найден", "VISE missing"),
        ["badge_bins_ok"] = ("Файлы мода готовы", "Mod files ready"),
        ["badge_bins_miss"] = ("Нужно скачать релиз", "Download release first"),

        ["sec_quick_game_title"] = ("Игра на консоли по умолчанию", "Default console game"),
        ["sec_quick_game_desc"] = ("Открывается первой на телевизоре Джейсона.", "Launches first on Jason's TV."),
        ["lbl_active_game"] = ("Активная игра", "Active game"),
        ["lbl_exe_path"] = ("Файл .exe", "Executable"),
        ["btn_pick_exe"] = ("Выбрать .exe", "Select .exe"),
        ["btn_manage_games"] = ("Все игры →", "All games →"),
        ["no_games_yet"] = ("Игры не добавлены. Выберите .exe файл.", "No games added yet. Select an .exe file."),

        ["btn_apply_install"] = ("Установить и применить", "Install & apply"),
        ["btn_launch_vodka"] = ("Запустить {0}", "Launch {0}"),
        ["btn_open_plugins"] = ("Открыть plugins", "Open plugins"),

        // Games tab
        ["sec_games_title"] = ("Библиотека игр", "Game library"),
        ["sec_games_desc"] = ("До 8 игр на консоли. Для Vulkan, OpenGL и DirectX 9, 10 или 12 включите в игре оконный режим или окно без рамки.", "Up to 8 games. For Vulkan, OpenGL and DirectX 9, 10 or 12, use windowed or borderless mode in the game."),
        ["engine_game"] = ("Vulkan / OpenGL / DX9, 10, 12", "Vulkan / OpenGL / DX9, 10, 12"),
        ["no_proxy"] = ("Без DLL", "No DLL"),
        ["btn_add_game"] = ("+ Добавить игру", "+ Add game"),
        ["btn_sync_proxies"] = ("Обновить прокси", "Sync proxies"),
        ["lbl_default_badge"] = ("Основная", "Default"),
        ["btn_make_default"] = ("Сделать основной", "Set default"),
        ["btn_edit"] = ("Изменить", "Edit"),
        ["btn_remove"] = ("Удалить", "Remove"),
        ["proxy_ok"] = ("Прокси установлен", "Proxy installed"),
        ["proxy_miss"] = ("Прокси не установлен", "Proxy missing"),
        ["exe_missing"] = ("Файл .exe не найден", "Executable missing"),
        ["engine_dx8"] = ("DirectX 8 (32-bit x86)", "DirectX 8 (32-bit x86)"),
        ["engine_dx11"] = ("DirectX 11 / Unity (64-bit x64)", "DirectX 11 / Unity (64-bit x64)"),
        ["engine_window"] = ("Окно / браузер (без DLL)", "Window / browser (no DLL)"),

        // Game editor panel
        ["edit_title_new"] = ("Добавить игру", "Add game"),
        ["edit_title_mod"] = ("Редактировать игру", "Edit game"),
        ["edit_name"] = ("Название", "Game name"),
        ["edit_sub"] = ("Подзаголовок на ТВ", "TV card subtitle"),
        ["edit_exe"] = ("Исполняемый файл (.exe)", "Executable (.exe)"),
        ["edit_args"] = ("Аргументы запуска (необязательно)", "Launch arguments (optional)"),
        ["edit_engine"] = ("Способ захвата", "Capture method"),
        ["btn_save_game"] = ("Сохранить", "Save"),
        ["btn_cancel"] = ("Отмена", "Cancel"),

        // Settings tab
        ["sec_display_title"] = ("Настройки экрана и управления", "Display & controls"),
        ["sub_display_title"] = ("Экран и производительность", "Display & performance"),
        ["lbl_sit_behavior"] = ("При посадке за консоль", "On sitting at console"),
        ["sit_picker"] = ("Меню выбора игр на 3D ТВ", "Open 3D TV game picker"),
        ["sit_direct"] = ("Сразу запускать выбранную игру", "Launch active game directly"),
        ["sit_manual"] = ("Только вручную по клавише", "Manual hotkey only"),

        ["lbl_output_mode"] = ("Режим вывода", "Output mode"),
        ["out_3d"] = ("3D экран телевизора (Bink2)", "3D TV screen (Bink2)"),
        ["out_2d"] = ("2D оверлей поверх экрана", "2D screen overlay"),

        ["lbl_fps_limit"] = ("Лимит FPS игры", "Game FPS limit"),
        ["fps_unlimited"] = ("Без лимита", "Unlimited"),

        ["lbl_brightness"] = ("Яркость 3D ТВ", "3D TV brightness"),
        ["lbl_aspect"] = ("Пропорции экрана", "Aspect ratio"),
        ["aspect_16_9"] = ("16:9 на весь экран ТВ", "16:9 fill TV"),
        ["aspect_4_3"] = ("4:3 оригинальные", "4:3 original"),

        ["lbl_tv_stabilizer"] = ("Стабилизатор FPS у ТВ", "TV FPS stabilizer"),
        ["stab_off"] = ("Выключен (FPS раннера)", "Off (runner FPS)"),
        ["stab_20"] = ("20 FPS у ТВ", "20 FPS at TV"),
        ["stab_25"] = ("25 FPS у ТВ (рекомендуется)", "25 FPS at TV (recommended)"),
        ["stab_30"] = ("30 FPS у ТВ", "30 FPS at TV"),

        ["lbl_block_native"] = ("Скрыть встроенные игры ТВ", "Hide native GTA VI TV games"),
        ["lbl_fast_bink"] = ("Ускорение 3D ТВ (Bink)", "3D TV acceleration (Bink)"),
        ["lbl_scanlines"] = ("Сканлайны (2D режим)", "Scanlines (2D mode)"),

        ["sec_keys_title"] = ("Горячие клавиши", "Hotkeys"),
        ["sec_keys_desc"] = ("Нажмите кнопку клавиши и выберите новую. Сохраняется в plugins/vc_console.ini.", "Click any key binding to reassign. Saved to plugins/vc_console.ini."),
        ["key_toggle"] = ("Меню выбора игр", "Game picker"),
        ["key_menu"] = ("Меню настроек мода", "In-game mod menu"),
        ["key_fullscreen"] = ("Полный экран", "Fullscreen toggle"),
        ["key_stop"] = ("Закрыть игру", "Stop running game"),
        ["key_mode3d"] = ("Режим 3D ТВ / 2D", "3D TV / 2D toggle"),
        ["key_press_any"] = ("Нажмите клавишу...", "Press a key..."),
        ["btn_reset_keys"] = ("Сбросить", "Reset"),
        ["btn_save_settings"] = ("Сохранить настройки", "Save settings"),

        // Phone apps (VicePhone: TikTok & YouTube)
        ["sec_phone_title"] = ("Телефон Джейсона (TikTok и YouTube)", "Jason's Phone (TikTok & YouTube)"),
        ["sec_phone_desc"] = ("Добавляет иконки TikTok и YouTube прямо в телефон GTA VI. F9 — быстрый вызов, F10 — окно входа/поиска, Tab — переключение, Y — Shorts / полный YouTube.", "Adds native TikTok and YouTube icons to Jason's phone in GTA VI. F9 quick toggle, F10 interactive/login window, Tab switch, Y Shorts / full YouTube."),
        ["lbl_phone_enabled"] = ("TikTok и YouTube на телефоне", "TikTok & YouTube on phone"),
        ["lbl_phone_yt_mode"] = ("Иконка YouTube открывает", "YouTube icon opens"),
        ["phone_yt_shorts"] = ("YouTube Shorts (вертикальные)", "YouTube Shorts (vertical feed)"),
        ["phone_yt_full"] = ("Полный YouTube (m.youtube.com)", "Full YouTube (m.youtube.com)"),
        ["lbl_phone_proxy"] = ("Прокси (пусто = VPN / система)", "Proxy (empty = VPN / system)"),
        ["lbl_phone_hints"] = ("Подсказки клавиш на телефоне", "Show control hints on phone"),
        ["lbl_phone_gpu"] = ("GPU-ускорение WebView2", "WebView2 GPU acceleration"),
        ["lbl_phone_mouse_key"] = ("Режим мыши в телефоне (также СКМ)", "Phone mouse cursor key (also MMB)"),

        // Auto-Updater (ViceBox + VISE via GitHub & GTAHub Mirror)
        ["sec_update_title"] = ("Обновления", "Updates"),
        ["sec_update_desc"] = ("GitHub и зеркало GTAHub для ViceBox, а также обновления VISE.", "GitHub and GTAHub mirror for ViceBox, plus VISE updates."),
        ["lbl_update_source"] = ("Источник и зеркало", "Source & mirror"),
        ["upd_src_auto"] = ("Авто: GitHub → зеркало GTAHub", "Auto: GitHub → GTAHub mirror"),
        ["upd_src_github"] = ("Только GitHub", "GitHub only"),
        ["upd_src_gtahub"] = ("Только GTAHub (зеркало)", "GTAHub mirror only"),
        ["lbl_auto_check"] = ("Проверять при запуске", "Check on startup"),
        ["btn_check_update"] = ("Проверить", "Check now"),
        ["btn_install_update"] = ("Обновить ViceBox ({0})", "Update ViceBox ({0})"),
        ["btn_download_release"] = ("Скачать релиз {0}", "Download {0}"),
        ["btn_open_release"] = ("Релиз", "Release notes"),
        ["btn_update_all"] = ("Обновить всё", "Update all"),
        ["btn_install_vise"] = ("Установить VISE {0}", "Install VISE {0}"),
        ["btn_update_vise"] = ("Обновить VISE ({0})", "Update VISE ({0})"),
        ["upd_status_idle"] = ("ViceBox v{0}", "ViceBox v{0}"),
        ["upd_status_checking"] = ("Проверяем обновления ViceBox и VISE...", "Checking ViceBox and VISE updates..."),
        ["upd_status_uptodate"] = ("ViceBox v{0} актуален ({1}, {2})", "ViceBox v{0} up to date ({1}, {2})"),
        ["upd_status_available"] = ("ViceBox: доступно {0} (сейчас v{1}, {2})", "ViceBox: {0} available (current v{1}, {2})"),
        ["upd_status_bootstrap"] = ("ViceBox: нет файлов мода, скачайте {0} ({1})", "ViceBox: mod files missing, download {0} ({1})"),
        ["upd_status_mirror_fallback"] = ("GitHub недоступен, используем зеркало GTAHub.", "GitHub unreachable, switched to GTAHub mirror."),
        ["upd_status_error"] = ("ViceBox: ошибка проверки ({0})", "ViceBox: check failed ({0})"),
        ["vise_status_idle"] = ("VISE {0}", "VISE {0}"),
        ["vise_status_no_folder"] = ("VISE: сначала укажите папку раннера", "VISE: select runner folder first"),
        ["vise_status_uptodate"] = ("VISE v{0} актуален ({1})", "VISE v{0} up to date ({1})"),
        ["vise_status_available"] = ("VISE: доступно {0} (сейчас v{1})", "VISE: {0} available (current v{1})"),
        ["vise_status_missing"] = ("VISE не установлен (доступен {0})", "VISE not installed ({0} available)"),
        ["vise_status_error"] = ("VISE: ошибка проверки ({0})", "VISE: check failed ({0})"),
        ["upd_stage_downloading"] = ("{0}: загрузка с {1} ({2}%, {3} / {4})", "{0}: downloading from {1} ({2}%, {3} / {4})"),
        ["upd_stage_mirror_retry"] = ("{0}: повтор через зеркало {1}...", "{0}: retrying via {1} mirror..."),
        ["upd_stage_verifying"] = ("{0}: проверка SHA-256...", "{0}: verifying SHA-256..."),
        ["upd_stage_extracting"] = ("{0}: распаковка архива...", "{0}: extracting archive..."),
        ["upd_stage_applying"] = ("{0}: установка файлов...", "{0}: installing files..."),
        ["upd_stage_vise_installing"] = ("VISE: установка в папку раннера...", "VISE: installing into runner folder..."),
        ["upd_notice_link"] = (" · Доступно обновление ({0})", " · Update available ({0})"),

        // Toasts & dialogs
        ["msg_vodka_running_block"] = ("Сначала закройте {0}, чтобы изменить файлы мода.", "Close {0} before modifying mod files."),
        ["msg_saved_ok"] = ("Настройки и файлы мода применены.", "Mod settings and files applied."),
        ["msg_enabled_ok"] = ("Мод включён. Консоль будет активна при следующем запуске GTA VI.", "Mod enabled. Console will be active next launch."),
        ["msg_disabled_ok"] = ("Мод отключён (перемещён в plugins\\.disabled).", "Mod disabled (moved to plugins\\.disabled)."),
        ["msg_uninstall_confirm"] = ("Удалить файлы мода (vc_console.asi, vc_console.ini и прокси-DLL из папок игр)?\nVISE и сохранения затронуты не будут.", "Uninstall mod files (vc_console.asi, vc_console.ini, and game proxy DLLs)?\nVISE and saves will not be touched."),
        ["msg_uninstalled_ok"] = ("Мод удалён.", "Mod uninstalled."),
        ["msg_proxies_synced"] = ("Прокси-DLL обновлены для всех игр.", "Proxy DLLs synced for all games."),
        ["msg_vodka_launched"] = ("Запускаем {0}...", "Launching {0}..."),
        ["msg_no_binaries"] = ("Файлы мода (vc_console.asi) не найдены. Скачайте релиз в блоке «Обновления».", "Mod files (vc_console.asi) missing. Download the release in Updates."),
        ["msg_invalid_vodka"] = ("Укажите папку раннера GTA VI с установленным VISE.", "Select a valid GTA VI runner folder with VISE installed."),
        ["msg_vise_missing"] = ("В выбранной папке нет VISE. Установите его в блоке «Обновления».", "VISE is missing in this folder. Install it in the Updates section."),
        ["msg_remove_proxy_ask"] = ("Удалить также прокси-DLL мода из папки этой игры?", "Also remove the mod proxy DLL(s) from this game's folder?"),
        ["msg_max_games"] = ("Достигнут лимит: максимум 8 игр.", "Limit reached: maximum 8 games."),
        ["msg_game_saved"] = ("Игра сохранена.", "Game saved."),
        ["dlg_confirm_title"] = ("Подтверждение", "Confirmation"),
        ["msg_updated_success"] = ("ViceBox обновлён до {0} ({1}).", "ViceBox updated to {0} ({1})."),
        ["msg_vise_updated_ok"] = ("VISE обновлён до {0}. Настройки и моды сохранены.", "VISE updated to {0}. Settings and mods preserved."),
        ["msg_update_restarting"] = ("Обновление {0} установлено. Перезапускаем лаунчер...", "Update {0} installed. Restarting launcher..."),
        ["msg_update_vodka_running"] = ("Закройте {0} перед установкой обновлений.", "Close {0} before installing updates."),
    };

    public void SetLanguage(string lang)
    {
        CurrentLang = (lang?.ToLowerInvariant() == "en") ? "en" : "ru";
    }

    public string T(string key)
    {
        if (Strings.TryGetValue(key, out var pair))
        {
            return CurrentLang == "en" ? pair.En : pair.Ru;
        }
        return key;
    }
}
