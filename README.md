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
- 備份結果壓縮為 `.zip`。工具依序使用 7-Zip、`tar.exe`、PowerShell `Compress-Archive`。
- 可另外匯出、匯入「列印管理」格式 `.printerExport`（`PrintBrm.exe`，整台全部印表機）。
- 「儲存設定」把目錄、選項、勾選的印表機存到 exe 旁的 `PrinterDriverBackup.xml`。
- 執行紀錄寫入 `printer_backup.log`。

## 需求

- 執行：Windows x64，系統管理員權限（啟動時會要求 UAC）。
- 編譯：Visual Studio 2022 或 Build Tools（含 C++ x64 工具與 Windows SDK）。

## 編譯

```powershell
.\build.bat
```

產出 `PrinterDriverBackup.exe`。版號為編譯時間 `yyyy.MM.dd.HHmmss`。圖示依 `powerpoint.svg` 的圖形重繪，座標寫在 `build.bat`。

### 簽章

`build.bat` 最後呼叫 `sign.ps1` 簽章。憑證來源依序：

| 環境變數 | 來源 |
|---|---|
| `SIGN_PFX`（加 `SIGN_PFX_PASSWORD`） | `.pfx` 檔 |
| `SIGN_THUMBPRINT` | 憑證存放區現有憑證 |
| 都未設定 | 在 `CurrentUser\My` 建立自簽憑證 |

`SIGN_TIMESTAMP_URL` 可加時間戳記（需要網路）。自簽憑證在其他電腦不受信任。

## 使用

1. 備份頁勾選印表機，選備份目錄，按「開始備份」。
2. 還原頁選備份目錄，勾選項目，按「開始還原」。

## 限制

- 虛擬印表機（FinePrint、pdfFactory、Power PDF、Right PDF、Microsoft Print to PDF、OneNote、XPS）不備份驅動程式，需用原廠安裝程式重裝。
- 已存在的連接埠與印表機會略過，不覆蓋。
- 還原連接埠設定時會重新啟動 Print Spooler。
- 列印喜好設定只含全域預設，不含各使用者的個人設定。
- 備份內容未加密。
