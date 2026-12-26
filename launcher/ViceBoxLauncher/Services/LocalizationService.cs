using System.Collections.Generic;

namespace ViceBoxLauncher.Services;

public class LocalizationService
{
    public string CurrentLang { get; private set; } = "ru";

    private static readonly Dictionary<string, (string Ru, string En)> Strings = new()
    {
        ["app_title"] = ("VICEBOX — Консоль для GTA VI", "VICEBOX — GTA VI Console Launcher"),
        ["app_subtitle"] = ("3D ТВ Мульти-игровая консоль для GTA VI (VODKA / Vodka Continued / TEQUILA / LARP + VISE)", "3D TV Multi-Game Console for GTA VI (VODKA / Vodka Continued / TEQUILA / LARP + VISE)"),

        // Sidebar
        ["mod_switch_title"] = ("Состояние мода", "Mod Status"),
        ["mod_enabled"] = ("МОД ВКЛЮЧЁН", "MOD ENABLED"),
        ["mod_disabled"] = ("МОД ОТКЛЮЧЁН", "MOD DISABLED"),
        ["mod_not_installed"] = ("НЕ УСТАНОВЛЕН", "NOT INSTALLED"),
        ["mod_no_vodka"] = ("УКАЖИТЕ ПАПКУ", "SELECT FOLDER"),
        ["mod_no_vise"] = ("НУЖЕН VISE", "VISE REQUIRED"),

        ["nav_overview"] = ("Обзор и запуск", "Overview & Launch"),
        ["nav_games"] = ("Игры на консоли", "Console Games"),
        ["nav_settings"] = ("Настройки и бинды", "Settings & Keybinds"),

        ["vodka_running"] = ("GTA VI ({0}): Запущена", "GTA VI ({0}): Running"),
        ["vodka_stopped"] = ("GTA VI ({0}): Не запущена", "GTA VI ({0}): Not running"),
        ["btn_uninstall"] = ("Удалить мод", "Uninstall Mod"),

        // Overview tab
        ["sec_vodka_title"] = ("Папка раннера GTA VI (VODKA / Continued / TEQUILA / LARP / LMB)", "GTA VI Runner Folder (VODKA / Continued / TEQUILA / LARP / LMB)"),
        ["sec_vodka_desc"] = ("Выберите папку любого совместимого раннера (VODKA, Vodka Continued, TEQUILA, LARP/LMB, Anachronic и др.) с установленным VISE.", "Select any compatible runner folder (VODKA, Vodka Continued, TEQUILA, LARP/LMB, Anachronic, etc.) with VISE installed."),
        ["btn_browse"] = ("Обзор...", "Browse..."),
        ["btn_autodetect"] = ("Найти", "Auto"),
        ["badge_vodka_ok"] = ("Раннер: {0}", "Runner: {0}"),
        ["badge_vodka_miss"] = ("Раннер не найден", "Runner not found"),
        ["badge_vise_ok"] = ("VISE установлен", "VISE installed"),
        ["badge_vise_miss"] = ("VISE не найден (vise_core.dll)", "VISE missing (vise_core.dll)"),
        ["badge_bins_ok"] = ("Файлы мода готовы", "Mod binaries ready"),
        ["badge_bins_miss"] = ("Соберите мод (build.ps1)", "Build mod first (build.ps1)"),

        ["sec_quick_game_title"] = ("Активная игра по умолчанию (.exe)", "Default Console Game (.exe)"),
        ["sec_quick_game_desc"] = ("Выберите игру, которая будет выделена первой на телевизоре Джейсона, или быстро укажите другой .exe файл.", "Pick the default game on Jason's TV or quickly select another .exe executable."),
        ["lbl_active_game"] = ("Выбранная игра:", "Active game:"),
        ["lbl_exe_path"] = ("Путь к EXE:", "EXE path:"),
        ["btn_pick_exe"] = ("Выбрать .exe...", "Select .exe..."),
        ["btn_manage_games"] = ("Все игры →", "All Games →"),
        ["no_games_yet"] = ("Игры ещё не добавлены — нажмите «Выбрать .exe...»", "No games added yet — click \"Select .exe...\""),

        ["btn_apply_install"] = ("Установить / Применить настройки", "Install / Apply Changes"),
        ["btn_launch_vodka"] = ("Запустить GTA VI ({0})", "Launch GTA VI ({0})"),
        ["btn_open_plugins"] = ("Открыть папку plugins", "Open plugins folder"),

        // Games tab
        ["sec_games_title"] = ("Библиотека игр консоли", "Console Game Library"),
        ["sec_games_desc"] = ("Добавляйте до 8 игр (DirectX 8 x86 или DirectX 11 / Unity x64). Прокси-DLL устанавливаются автоматически рядом с .exe и не влияют на обычный запуск игры вне GTA VI.", "Add up to 8 games (DirectX 8 x86 or DirectX 11 / Unity x64). Proxy DLLs are installed next to each .exe and stay 100% transparent when launched standalone."),
        ["btn_add_game"] = ("+ Добавить игру (.exe)", "+ Add Game (.exe)"),
        ["btn_sync_proxies"] = ("Обновить прокси-DLL", "Sync Proxy DLLs"),
        ["lbl_default_badge"] = ("ПО УМОЛЧАНИЮ", "DEFAULT"),
        ["btn_make_default"] = ("Сделать основной", "Set Default"),
        ["btn_edit"] = ("Изменить", "Edit"),
        ["btn_remove"] = ("Удалить", "Remove"),
        ["proxy_ok"] = ("Прокси-DLL установлен", "Proxy DLL installed"),
        ["proxy_miss"] = ("Прокси-DLL не установлен", "Proxy DLL not installed"),
        ["exe_missing"] = ("Файл .exe не найден!", ".exe file not found!"),
        ["engine_dx8"] = ("DirectX 8 (32-bit x86)", "DirectX 8 (32-bit x86)"),
        ["engine_dx11"] = ("DirectX 11 / Unity (64-bit x64)", "DirectX 11 / Unity (64-bit x64)"),

        // Game editor panel
        ["edit_title_new"] = ("Добавить игру на консоль", "Add Console Game"),
        ["edit_title_mod"] = ("Редактирование игры", "Edit Game"),
        ["edit_name"] = ("Название игры", "Game Name"),
        ["edit_sub"] = ("Подзаголовок (на карточке ТВ)", "Subtitle (shown on TV card)"),
        ["edit_exe"] = ("Исполняемый файл (.exe)", "Executable (.exe)"),
        ["edit_args"] = ("Аргументы запуска (необязательно)", "Launch Arguments (optional)"),
        ["edit_engine"] = ("Тип графики / Прокси-DLL", "Graphics API / Proxy DLL"),
        ["btn_save_game"] = ("Сохранить игру", "Save Game"),
        ["btn_cancel"] = ("Отмена", "Cancel"),

        // Settings tab
        ["sec_display_title"] = ("Настройки телевизора и производительности", "TV Display & Performance"),
        ["lbl_sit_behavior"] = ("При посадке за консоль Джейсона", "When sitting at Jason's console"),
        ["sit_picker"] = ("Открывать меню выбора игр на 3D ТВ", "Open 3D TV Game Picker"),
        ["sit_direct"] = ("Сразу запускать выбранную игру", "Directly launch active game"),
        ["sit_manual"] = ("Не запускать автоматически (только по кнопке)", "Manual only (via hotkey)"),

        ["lbl_output_mode"] = ("Режим вывода изображения", "Display output mode"),
        ["out_3d"] = ("3D Экран телевизора (Bink2 — рекомендуется)", "3D In-World TV Screen (Bink2 — recommended)"),
        ["out_2d"] = ("2D Оверлей поверх экрана", "2D Screen Overlay"),

        ["lbl_fps_limit"] = ("Лимит FPS игры на консоли", "Console game FPS limit"),
        ["fps_unlimited"] = ("Без лимита", "Unlimited"),

        ["lbl_brightness"] = ("Яркость экрана 3D ТВ", "3D TV brightness"),
        ["lbl_aspect"] = ("Пропорции экрана", "Aspect ratio"),
        ["aspect_16_9"] = ("16:9 Полный экран ТВ", "16:9 Fill TV screen"),
        ["aspect_4_3"] = ("4:3 Оригинальные пропорции", "4:3 Original aspect"),

        ["lbl_fast_bink"] = ("Ускорение 3D ТВ (Zero-Decode Fast Path)", "3D TV Acceleration (Zero-Decode Fast Path)"),
        ["lbl_scanlines"] = ("Эффект сканлайнов (для 2D режима)", "CRT Scanlines (2D overlay mode)"),

        ["sec_keys_title"] = ("Горячие клавиши в GTA VI", "In-Game Hotkeys"),
        ["sec_keys_desc"] = ("Нажмите на кнопку с клавишей, затем нажмите нужную клавишу на клавиатуре.", "Click a key button, then press any key on your keyboard."),
        ["key_toggle"] = ("Открыть меню выбора игр", "Open Game Picker"),
        ["key_menu"] = ("Меню настроек мода в игре", "In-Game Settings Menu"),
        ["key_fullscreen"] = ("Полный экран / Выход", "Toggle Fullscreen"),
        ["key_stop"] = ("Закрыть запущенную игру", "Stop Running Game"),
        ["key_mode3d"] = ("Переключить 3D ТВ / 2D оверлей", "Toggle 3D TV / 2D Overlay"),
        ["key_press_any"] = ("Нажмите клавишу...", "Press a key..."),
        ["btn_reset_keys"] = ("Сбросить бинды", "Reset Keybinds"),
        ["btn_save_settings"] = ("Сохранить настройки", "Save Settings"),

        // Toasts & messages
        ["msg_vodka_running_block"] = ("Сначала закройте GTA VI ({0}), чтобы изменить файлы мода!", "Please close GTA VI ({0}) first before modifying mod files!"),
        ["msg_saved_ok"] = ("Настройки и файлы мода успешно применены!", "Mod settings and files applied successfully!"),
        ["msg_enabled_ok"] = ("Мод включён! При следующем запуске GTA VI консоль будет активна.", "Mod enabled! Console will be active next time you launch GTA VI."),
        ["msg_disabled_ok"] = ("Мод отключён (перемещён в plugins\\.disabled). Оригинальная GTA VI не затронута.", "Mod disabled (moved to plugins\\.disabled). Vanilla GTA VI restored."),
        ["msg_uninstall_confirm"] = ("Удалить файлы мода (vc_console.asi, vc_console.ini и прокси-DLL из папок игр)?\nСам VISE и сохранения игр не будут затронуты.", "Uninstall mod files (vc_console.asi, vc_console.ini, and proxy DLLs from game folders)?\nVISE and your game saves will NOT be touched."),
        ["msg_uninstalled_ok"] = ("Мод полностью удалён.", "Mod completely uninstalled."),
        ["msg_proxies_synced"] = ("Прокси-DLL синхронизированы для всех игр!", "Proxy DLLs synced for all games!"),
        ["msg_vodka_launched"] = ("Запускаем GTA VI ({0})...", "Launching GTA VI ({0})..."),
        ["msg_no_binaries"] = ("Не найдены скомпилированные файлы мода (vc_console.asi). Сначала запустите build.ps1!", "Compiled mod binaries (vc_console.asi) not found. Run build.ps1 first!"),
        ["msg_invalid_vodka"] = ("Укажите папку раннера (VODKA, Vodka Continued, TEQUILA, LARP/LMB, Anachronic и др.) с установленным VISE.", "Please select a valid runner folder (VODKA, Vodka Continued, TEQUILA, LARP/LMB, Anachronic, etc.) with VISE installed."),
        ["msg_vise_missing"] = ("В выбранной папке не найден VISE (vise_core.dll). Сначала установите VISE!", "VISE (vise_core.dll) not found in the selected folder. Please install VISE first!"),
        ["msg_remove_proxy_ask"] = ("Также удалить прокси-DLL мода из папки этой игры?", "Also remove the mod proxy DLL(s) from this game's folder?"),
        ["msg_max_games"] = ("Достигнут лимит: максимум 8 игр в консоли.", "Limit reached: maximum 8 games on console."),
        ["msg_game_saved"] = ("Игра сохранена! Не забудьте нажать «Установить / Применить».", "Game saved! Click \"Install / Apply Changes\" to update config."),
        ["dlg_confirm_title"] = ("Подтверждение", "Confirmation"),
        ["lbl_tv_stabilizer"] = ("Авто-стабилизатор FPS у ТВ", "Smart TV FPS Stabilizer"),
        ["lbl_block_native"] = ("Блокировать встроенные игры ТВ GTA VI", "Block GTA VI built-in TV games"),
        ["engine_window"] = ("Окно / Браузер (без DLL, Chrome и др.)", "Window / Browser (No DLL, Chrome etc.)"),
        ["stab_off"] = ("Выкл (как в раннере)", "Off (use runner FPS)"),
        ["stab_20"] = ("20 FPS у ТВ (макс. стабильность)", "20 FPS at TV (max stability)"),
        ["stab_25"] = ("25 FPS у ТВ (рекомендуется)", "25 FPS at TV (recommended)"),
        ["stab_30"] = ("30 FPS у ТВ (плавно)", "30 FPS at TV (smooth)"),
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
