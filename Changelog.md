# Changelog

## 1.5.0

Changes since `v1.0.1`:

### Added

- **English and Italian interface.** Choose **Settings → Language → English** or **Italiano**. English is the default, and the app remembers your choice. Italian is available for menus, app dialogs, update prompts, batch statuses, and conversion warnings.
- **Restart after changing language.** Choose **Restart Now** to reopen the app in the selected language, or **Later** to keep working and apply it at the next launch. Restart is disabled while a batch operation is active or prepared JPEGs are waiting to be saved.

### Licensing

- Image Compression is now licensed under **GPLv3 (`GPL-3.0-only`)**. The About dialog shows the license name, and the full license text is included with the Windows installer, portable ZIP, and Linux Flatpak.

Native system dialogs may still follow the operating system’s language, and low-level diagnostics may remain in English. Custom size entry still uses a decimal point, such as `1.5`.
