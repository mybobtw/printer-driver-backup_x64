# 備份還原印表機驅動程式

指定印表機的驅動程式與設定備份、還原工具。Windows x64，MSVC C++17，原生 Win32 API，單一 `.exe`，不連網。

> 還原流程尚未完整實測。用於正式環境前，請先在測試機驗證。

## 功能

- 逐台勾選備份，依類型分為實體、網路共用、虛擬印表機。
- 備份內容：
  - 驅動程式套件
  - 連接埠設定（Raw / LPR、埠號、佇列名稱、SNMP）
  - 共用名稱、位置、註解、權限（SDDL）
  - 印表機屬性、預設列印喜好設定（DEVMODE）、裝置設定
- 每台印表機的設定寫入 `PrinterDriverBackup.xml`。
- 備份結果壓縮為 `.zip`。工具依序使用 7-Zip、`tar.exe`。兩者都沒有時（例如 Windows Server 2016 未裝 7-Zip），保留未壓縮的資料夾；可把 `7z.exe`、`7z.dll` 放在 exe 資料夾。
- 可另外匯出、匯入「列印管理」格式 `.printerExport`（`PrintBrm.exe`，整台全部印表機）。
- 「儲存設定」把目錄、選項、勾選的印表機存到 `PrinterDriverBackup.xml`。
- 執行紀錄寫入 `printer_backup.log`。
- 紀錄與設定放在 exe 資料夾；exe 在 `build/` 內時放在上一層（專案目錄）。

## 編譯

```powershell
.\build.bat
```

## 目錄

| 路徑 | 內容 |
|---|---|
| `src/` | 原始碼、資源、圖示、版號產生工具 |
| `docs/` | [使用說明](docs/使用說明.md)、[編譯與簽章](docs/編譯與簽章.md) |
| `build.bat` | 建置入口 |
| `build/` | 只放編譯出的 exe（不進版控） |
