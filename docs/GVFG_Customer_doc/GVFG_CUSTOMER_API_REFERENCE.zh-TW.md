# GVFG 客戶 API Reference

[English](GVFG_CUSTOMER_API_REFERENCE.md) | 繁體中文

SDK 4.1.0。Capture、OSD 與 Playback 是三個 DLL；Capture 與 Playback 使用各自的 API 與狀態碼，
OSD 使用 Capture 的 `gvfg_status_t`。

SDK 4.0.0 變更擷取 ABI：每個公開擷取結構都以 `struct_size` 開頭，`gvfg_poll_channel_event()`
改為回傳 `gvfg_event_t`，並新增輸入影像模式、時鐘與 API 版本查詢。使用本版 header、import library
與 DLL 重新編譯；不可混用 3.x 的二進位檔案。從 3.x 升級請先閱讀
[第 0 節](#0-從-sdk-3x-遷移到-400)。

- [從 SDK 3.x 遷移](#0-從-sdk-3x-遷移到-400)
- [擷取型別與常數](#1-gvfg-api-結構與常數)
- [擷取函式](#2-gvfg-api-函式)
- [OSD API](#3-osd-api)
- [播放影像型別](#4-playback-使用的影像型別)
- [播放 API、config 與限制](#5-統一-playback-api)

## 0. 從 SDK 3.x 遷移到 4.0.0

SDK 4.0.0 變更擷取 ABI。請使用同一個 4.0 套件中的 `include`、`lib` 與 `bin` 重新建置應用程式；
不可把 3.x 的 header 或 DLL 與 4.0 檔案混用。

### 0.1 每個結構都要設定 `struct_size`

每個公開擷取結構的第一個欄位都是 `uint32_t struct_size`。不論輸入或輸出，每次呼叫前都要設為
`sizeof(type)`。只清零的話 `struct_size` 為 0，呼叫會回傳 `GVFG_EINVAL`。

```c
/* 3.x 寫法：在 4.0 仍可編譯，但每次呼叫都會回傳 GVFG_EINVAL。 */
gvfg_frame_t frame = {0};

/* 4.0 寫法 */
gvfg_frame_t frame = {sizeof(gvfg_frame_t)};
```

`{0}` 仍可編譯，編譯器不會提示。請在程式中逐一搜尋下列型別：

| 結構 | 在下列呼叫前設定 `struct_size` |
| --- | --- |
| `gvfg_device_info_t` | `gvfg_enumerate_devices()`；陣列中每一個元素都要設定，不只 `[0]` |
| `gvfg_frame_t` | `gvfg_read_channel_frame()`，以及作為 GPU 轉換函式的 source |
| `gvfg_audio_format_t` | `gvfg_get_channel_audio_format()` |
| `gvfg_audio_frame_t` | `gvfg_read_channel_audio_frame()` |
| `gvfg_event_t` | `gvfg_poll_channel_event()`；迴圈中每次 poll 前都要重新設定 |
| `gvfg_signal_status_t` | `gvfg_get_channel_signal_status()` |
| `gvfg_video_mode_t` | `gvfg_get_channel_video_mode()` |
| `gvfg_runtime_info_t` | `gvfg_get_channel_runtime_info()` |
| `gvfg_sdi_info_t` | `gvfg_get_channel_sdi_info()` |
| `gvfg_hdmi_info_t`、`gvfg_hdmi_audio_info_t` | `gvfg_get_channel_hdmi_info()`、`gvfg_get_channel_hdmi_audio_info()` |
| `gvfg_chip_info_t` | `gvfg_get_chip_info()` |
| `gvfg_gpu_output_buffer_t` | `gvfg_gpu_convert_to_buffer()` |

傳給 `gvfg_release_channel_frame()` 或 `gvfg_release_channel_audio_frame()` 的 frame 就是 read
回傳的那一個，請原封不動傳回。

### 0.2 沒有設定 `struct_size` 的症狀

- `gvfg_enumerate_devices()` 回傳 `GVFG_EINVAL`（-1），而不是裝置數量。
- 其他函式回傳 `GVFG_EINVAL`，且不寫入輸出。`gvfg_read_channel_frame()` 被拒絕後，清零的
  `frame.data` 仍是 `NULL`；沒檢查回傳值就使用它，會讀到空指標。
- `gvfg_get_channel_last_sdk_error_detail()` 會指出參數名稱與收到的值，例如：

  ```text
  gvfg_read_channel_frame rejected: out_frame->struct_size is 0, expected at least 80;
  set it to sizeof(gvfg_frame_t) before the call
  ```

  真正傳入 NULL 時則回報 `out_frame is null`。SDK 4.0.0 的 DLL 會把兩種情況都回報為
  `out_frame is null or struct_size is invalid`。

### 0.3 呼叫順序

呼叫順序與 3.x 相同。每個回傳值都要檢查。

1. `gvfg_enumerate_devices()`
2. `gvfg_create()`
3. 選用：`gvfg_set_channel_zero_copy_enabled()`，必須在 open 之前。
4. `gvfg_open_channel()`
5. 選用：`gvfg_set_channel_audio_enabled()`、`gvfg_set_channel_video_format()`，在 open 之後、
   start 之前。
6. `gvfg_start_channel()`
7. `gvfg_read_channel_frame()` 與 `gvfg_release_channel_frame()`，每張 frame 各一次
8. `gvfg_stop_channel()` 與 `gvfg_destroy()`

程式啟動時，確認 header 與 `gvfg.dll` 的 major 版本相同：

```c
if (GVFG_API_VERSION_GET_MAJOR(gvfg_get_api_version()) != GVFG_API_VERSION_MAJOR) {
    /* header 與 gvfg.dll 來自不同的 major 版本。 */
}
```

### 0.4 其他 4.0.0 變更

- `gvfg_poll_channel_event()` 改為寫入 `gvfg_event_t`，不再是 `gvfg_event_type_t`；事件種類請讀
  `event.type`。
- `gvfg_event_t` 新增 `timestamp_ns`、`last_frame_id` 與 `gvfg_video_mode_t` 快照。
- `gvfg_frame_t` 新增 `frame_rate_num`、`frame_rate_den` 與 `scan`。
- 新增 `gvfg_get_api_version()`、`gvfg_get_clock_ns()`、`gvfg_get_channel_video_mode()` 與
  `gvfg_get_channel_event_wait_handle()`。
- OSD 與 Playback API 不變，但 `gvfg_osd.dll` 與 `gvfg_playback.dll` 也要使用同一個 4.0 建置。

### 0.5 4.0.1 變更

SDK 4.0.1 維持 4.0.0 的 ABI。直接替換 DLL 即可，以 4.0.0 建置的應用程式不需要重新編譯。

- 主程式先載入了較舊的 `msvcp140.dll` 時，DLL 也能正常運作。4.0.0 在主程式已載入 14.30 或更舊的
  `msvcp140.dll` 時（部分 Python 或 Java 環境會這樣），會在 `gvfg_open_channel()` 讀取位址 0 而當掉。
- 傳入的值不是有效的 handle 時，回傳 `GVFG_EINVAL`，不會當掉。例如已銷毀的 handle、第二次呼叫
  `gvfg_destroy()`，或存放 handle 的變數位址。請見 [`gvfg_handle`](#119-gvfg_handle)。
- 結構參數造成的 `GVFG_EINVAL` 會指出參數名稱，並說明是 NULL 還是 `struct_size` 太小。請見 [0.2](#02-沒有設定-struct_size-的症狀)。

### 0.6 4.1.0 變更

SDK 4.1.0 只在 4.0 上新增內容。以 4.0.x 建置的應用程式不需重新建置即可使用 4.1 DLL；要使用新增
內容時，請以 4.1 標頭重新建置。

- `gvfg_runtime_info_t` 新增 `delivered_audio_frames` 與 `delivered_audio_samples`。請見
  [1.12](#112-gvfg_runtime_info_t)。
- `gvfg_chip_info_t` 新增 `version_name`，即 `"YYYY-MM-DD HH:MM:SS"` 格式的晶片版本。請見
  [1.22](#122-gvfg_chip_info_t)。
- 新增 event、介面、scan、chroma、colorimetry 與 range 列舉的顯示名稱函式。請見
  [2.23a](#223a-列舉顯示名稱)。
- 明定 `GVFG_PIXFMT_YUY2`／`GVFG_PIXFMT_Y210` 與 `GVFG_PREVIEW_PIXFMT_YUY2`／
  `GVFG_PREVIEW_PIXFMT_Y210` 數值相同。請見 [1.3](#13-gvfg_pixel_format_t)。

以 4.1 建置、但可能載入 4.0 DLL 的應用程式，呼叫新函式前須先檢查 `gvfg_get_api_version()`，且只在
回傳的 `struct_size` 涵蓋新欄位時才讀取。4.0 DLL 對 `gvfg_runtime_info_t` 寫入 24 bytes，對
`gvfg_chip_info_t` 寫入 12 bytes。

## 1. GVFG API 結構與常數

說明 `gvfg_capture.h` 的所有公開常數、型別、結構；OSD 型別見第 3 節。

本節每個結構的第一個欄位都是 `uint32_t struct_size`，下列欄位表不再重複列出。

- 不論輸入或輸出，傳給任何函式前都要設定 `struct_size = sizeof(type)`，例如
  `gvfg_frame_t frame = {sizeof(gvfg_frame_t)};`。
- 小於該型別 4.0 大小的值會回傳 `GVFG_EINVAL`。
- 輸出時，SDK 最多寫入它已知的大小，並把 `struct_size` 設為實際寫入的 byte 數；超出部分維持不變。
  以較新標頭建置的應用程式可比較 `struct_size` 與 `offsetof()`，判斷哪些欄位已填入。
- 之後的 minor 版本只會在尾端新增欄位，既有 offset 不變。
- `gvfg_event_t.mode` 是巢狀的 `gvfg_video_mode_t`，SDK 也會設定它的 `struct_size`。

### 1.1 公開常數

| 常數                      | 值            | 說明                            |
| ----------------------- | ------------:| ----------------------------- |
| `GVFG_MAX_DEVICES`      | 16           | 一次最多列舉的裝置數                    |
| `GVFG_TIMEOUT_INFINITE` | `UINT32_MAX` | 無限等待；`timeout_ms == 0` 則完全不等待 |
| `GVFG_API_VERSION_MAJOR`、`_MINOR`、`_PATCH` | 4、0、1 | 標頭的 API 版本 |
| `GVFG_API_VERSION`      | 巨集          | 標頭的 `GVFG_MAKE_API_VERSION(MAJOR, MINOR, PATCH)` |

| 巨集 | 說明 |
| --- | --- |
| `GVFG_MAKE_API_VERSION(major, minor, patch)` | 將版本編碼為 `major << 22 \| minor << 12 \| patch` |
| `GVFG_API_VERSION_GET_MAJOR(v)`、`_GET_MINOR(v)`、`_GET_PATCH(v)` | 解碼 `gvfg_get_api_version()` 回傳的版本 |

### 1.2 `gvfg_status_t`

`gvfg_status_t` 是 32-bit 整數。`0` 表示成功，失敗時回傳負數的 `GVFG_E*` 狀態。

| 成員              | 值   | 說明                                             |
| --------------- | ---:| ---------------------------------------------- |
| `GVFG_OK`       | 0   | 成功                                             |
| `GVFG_EINVAL`   | -1  | NULL pointer、無效 channel、buffer 大小或 token 等參數錯誤 |
| `GVFG_ENODEV`   | -2  | 找不到裝置或裝置無法開啟                                   |
| `GVFG_ESTATE`   | -3  | 呼叫順序或目前 session 狀態不允許此操作                       |
| `GVFG_EIO`      | -4  | SDK I/O、GPU 或其他處理失敗                            |
| `GVFG_ENOTSUP`  | -5  | 不支援指定功能或格式                                     |
| `GVFG_ETIMEOUT` | -6  | 在期限內等不到 frame、event 或操作完成                      |
| `GVFG_EBUSY`    | -7  | 裝置或 capture resource 正在使用中                     |

統一以 `status != GVFG_OK` 判斷失敗，不可使用 Windows `FAILED()`／`SUCCEEDED()`。
`gvfg_strerror()` 回傳對應的公開英文錯誤說明。

### 1.3 `gvfg_pixel_format_t`

| 成員                    | 值   | 說明                                                            |
| --------------------- | ---:| ------------------------------------------------------------- |
| `GVFG_PIXFMT_UNKNOWN` | 0   | 未知或尚無有效訊號格式                                                   |
| `GVFG_PIXFMT_YUY2`    | 1   | 8-bit packed YUV 4:2:2；byte order Y0 U0 Y1 V0，每 pixel 2 bytes |
| `GVFG_PIXFMT_Y210`    | 2   | 10-bit packed YUV 4:2:2；目前每 pixel 4 bytes                     |

`GVFG_PIXFMT_YUY2`、`GVFG_PIXFMT_Y210` 與 `gvfg_playback.h` 的 `GVFG_PREVIEW_PIXFMT_YUY2`、
`GVFG_PREVIEW_PIXFMT_Y210`（[4.1](#41-preview-型別)）數值相同，SDK 保證這一點，擷取 frame 的
`pixel_format` 可以直接傳給 Playback。

### 1.4 `gvfg_channel_t`

| 成員               | 值   | 說明       |
| ---------------- | ---:| -------- |
| `GVFG_CHANNEL_0` | 0   | 裝置輸入通道 0 |
| `GVFG_CHANNEL_1` | 1   | 裝置輸入通道 1 |

### 1.5 `gvfg_video_interface_t`

| 成員                          | 值   | 說明         |
| --------------------------- | ---:| ---------- |
| `GVFG_INPUT_INTERFACE_SDI`  | 0   | SDI input  |
| `GVFG_INPUT_INTERFACE_HDMI` | 1   | HDMI input |

### 1.6 `gvfg_sdi_mode_t`

| 成員                       | 值   | 說明           |
| ------------------------ | ---:| ------------ |
| `GVFG_SDI_INPUT_MODE_HD` | 0   | HD-SDI input |
| `GVFG_SDI_INPUT_MODE_SD` | 1   | SD-SDI input |
| `GVFG_SDI_INPUT_MODE_3G` | 2   | 3G-SDI input |

### 1.7 `gvfg_sdi_resolution_t`

| 成員                                                 | 值     | 說明                       |
| -------------------------------------------------- | -----:| ------------------------ |
| `GVFG_SDI_INPUT_RESOLUTION_SMPTE_ST_274_1920X1080` | `0x0` | SMPTE ST 274，1920 x 1080 |
| `GVFG_SDI_INPUT_RESOLUTION_SMPTE_ST_296_1280X720`  | `0x1` | SMPTE ST 296，1280 x 720  |
| `GVFG_SDI_INPUT_RESOLUTION_SMPTE_2048_2048X1080`   | `0x2` | SMPTE 2048，2048 x 1080   |
| `GVFG_SDI_INPUT_RESOLUTION_SMPTE_295_1920X1080`    | `0x3` | SMPTE 295，1920 x 1080    |
| `GVFG_SDI_INPUT_RESOLUTION_NTSC_720X486`           | `0x8` | NTSC，720 x 486           |
| `GVFG_SDI_INPUT_RESOLUTION_PAL_720X576`            | `0x9` | PAL，720 x 576            |
| `GVFG_SDI_INPUT_RESOLUTION_UNKNOWN`                | `0xF` | 未知或不支援的 resolution       |

### 1.8 `gvfg_sdi_fps_t`

| 成員                         | 值     | 說明             |
| -------------------------- | -----:| -------------- |
| `GVFG_SDI_INPUT_FPS_NONE`  | `0x0` | 無可用 frame rate |
| `GVFG_SDI_INPUT_FPS_23_98` | `0x2` | 23.98 fps      |
| `GVFG_SDI_INPUT_FPS_24`    | `0x3` | 24 fps         |
| `GVFG_SDI_INPUT_FPS_47_95` | `0x4` | 47.95 fps      |
| `GVFG_SDI_INPUT_FPS_25`    | `0x5` | 25 fps         |
| `GVFG_SDI_INPUT_FPS_29_97` | `0x6` | 29.97 fps      |
| `GVFG_SDI_INPUT_FPS_30`    | `0x7` | 30 fps         |
| `GVFG_SDI_INPUT_FPS_48`    | `0x8` | 48 fps         |
| `GVFG_SDI_INPUT_FPS_50`    | `0x9` | 50 fps         |
| `GVFG_SDI_INPUT_FPS_59_94` | `0xA` | 59.94 fps      |
| `GVFG_SDI_INPUT_FPS_60`    | `0xB` | 60 fps         |

### 1.9 `gvfg_device_info_t`

由 `gvfg_enumerate_devices()` 填入。陣列中每個 entry 都要設定 `struct_size`。

| 欄位     | 型別          | 說明                                      |
| ------ | ----------- | --------------------------------------- |
| `name` | `char[128]` | 供 UI／log 顯示的 UTF-8、null-terminated 裝置名稱 |

### 1.10 `gvfg_sdi_info_t`

由 `gvfg_get_channel_sdi_info()` 填入。數值欄位可供程式判斷；對應的 `*_name`
欄位是可直接用於 UI 或 log 的 null-terminated 英文字串。

| 欄位                         | 型別                      | 說明                               |
| -------------------------- | ----------------------- | -------------------------------- |
| `connected`                | `int`                   | 非 0 表示 SDI 輸入訊號已 lock            |
| `mode`                     | `gvfg_sdi_mode_t`       | 偵測到的 SDI link mode               |
| `resolution`               | `gvfg_sdi_resolution_t` | 偵測到的 SDI resolution code         |
| `fps`                      | `gvfg_sdi_fps_t`        | 偵測到的 SDI frame-rate code         |
| `progressive`              | `int`                   | 非 0 為 progressive；0 為 interlaced |
| `level_b`                  | `int`                   | 非 0 表示 3G-SDI Level B            |
| `st352_payload`            | `uint32_t`              | SMPTE ST 352 payload identifier  |
| `error_count`              | `uint32_t`              | 裝置回報的 signal error count         |
| `signal_lock_name[32]`     | `char[32]`              | Signal lock 說明                   |
| `mode_name[16]`            | `char[16]`              | SDI mode 名稱                      |
| `resolution_name[64]`      | `char[64]`              | Resolution 名稱                    |
| `fps_name[24]`             | `char[24]`              | Frame-rate 名稱                    |
| `scan_name[16]`            | `char[16]`              | Scan mode 名稱                     |
| `st352_format_name[64]`    | `char[64]`              | ST 352 format 名稱                 |
| `st352_fps_name[24]`       | `char[24]`              | ST 352 frame-rate 名稱             |
| `st352_chroma_name[36]`    | `char[36]`              | ST 352 chroma 名稱                 |
| `st352_bit_depth_name[24]` | `char[24]`              | ST 352 bit-depth 名稱              |

### 1.11 `gvfg_signal_status_t`

由 `gvfg_get_channel_signal_status()` 填入。

| 欄位                | 型別    | 說明                                         |
| ----------------- | ----- | ------------------------------------------ |
| `connected`       | `int` | 非 0 表示查詢的 channel 目前有有效輸入訊號                |
| `channel`         | `int` | 本次查詢對應的 `gvfg_channel_t` 值                 |
| `width`           | `int` | 連線時的輸入寬度；未連線時為 0                           |
| `height`          | `int` | 連線時的輸入高度；未連線時為 0                           |
| `pixel_format`    | `int` | 實際 frame payload 的 `gvfg_pixel_format_t` 值 |
| `bit_depth`       | `int` | 從 payload 格式取得的每色彩 channel bit depth       |
| `video_interface` | `int` | `gvfg_video_interface_t`，為 SDI 或 HDMI      |

### 1.12 `gvfg_runtime_info_t`

由 `gvfg_get_channel_runtime_info()` 填入。Channel 從 stopped 成功進入新的 running
session 時重設統計；對已 running 的 channel 再次呼叫 Start 不會重設。

| 欄位                 | 型別         | 說明                                                          |
| ------------------ | ---------- | ----------------------------------------------------------- |
| `capture_fps`      | `double`   | `gvfg_read_channel_frame()` 每秒回傳的 frame 數，於每次 read 回傳時以 steady clock 計時；視窗從回傳的 frame 開始，到至少 1 秒後的 frame 結束，視窗結束時才更新，因此第一個視窗結束前為 0；超過 1 秒沒有回傳 frame 時為 0，之後的第一個 frame 開始新的視窗 |
| `delivered_frames` | `uint64_t` | 此次 running session 中成功交付給 caller 的 frame 數                  |
| `delivered_audio_frames` | `uint64_t` | 自 4.1 起。此次 running session 中 `gvfg_read_channel_audio_frame()` 回傳的 buffer 數；audio 未啟用時為 0 |
| `delivered_audio_samples` | `uint64_t` | 自 4.1 起。這些 buffer 內的 PCM sample frame 數（每個聲道各一個 sample）；除以取樣率即為已交付的長度 |

4.1 新增的欄位只在 `struct_size` 涵蓋時才寫入；4.0 大小（24 bytes）的結構仍會被接受，並取得前三個欄位。

### 1.13 `gvfg_frame_t`

由 `gvfg_read_channel_frame()` 填入，也是稍後傳給 `gvfg_release_channel_frame()` 的 frame descriptor。

| 欄位                 | 型別             | 說明                                        |
| ------------------ | -------------- | ----------------------------------------- |
| `data`             | `const void *` | 借用的 frame buffer；release 或 stop 後失效       |
| `data_size`        | `uint64_t`     | 此 frame payload 的總 byte 數                 |
| `width`            | `int`          | frame 寬度，單位 pixel                         |
| `height`           | `int`          | frame 高度，單位 pixel                         |
| `row_stride_bytes` | `int`          | 相鄰兩列起點間距，單位 byte；處理每列時必須使用此值              |
| `pixel_format`     | `int`          | `gvfg_pixel_format_t` 值                   |
| `bit_depth`        | `int`          | 原生 frame 每色彩 channel 的 bit depth          |
| `frame_id`         | `uint64_t`     | SDK 成功交付序號；每次 channel Start 從 1 重新開始      |
| `timestamp_ns`     | `uint64_t`     | SDK 交付時間，使用 `gvfg_get_clock_ns()` 的時鐘，與 audio 相同 |
| `frame_rate_num`   | `uint32_t`     | 擷取此 frame 時的輸入幀率分子；見 `gvfg_video_mode_t` |
| `frame_rate_den`   | `uint32_t`     | 輸入幀率分母；未知時為 `0`                   |
| `scan`             | `int32_t`      | 擷取此 frame 時輸入的 `gvfg_scan_t`          |

Caller 應把 read 取得的 descriptor 傳回 release；SDK 以 `data + frame_id` 確認目前 held frame。

### 1.14 `gvfg_audio_format_t`

由 `gvfg_get_channel_audio_format()` 填入，只包含 Application 建立播放或錄音
格式所需的 PCM metadata。

| 欄位                | 型別         | 說明                        |
| ----------------- | ---------- | ------------------------- |
| `sample_rate`     | `uint32_t` | 每秒 sample 數               |
| `channels`        | `uint32_t` | interleaved PCM channel 數 |
| `bits_per_sample` | `uint32_t` | 每個 PCM sample 的 bit 數     |

每個 audio frame 的有效資料長度由 `gvfg_audio_frame_t.data_size` 提供。

### 1.15 `gvfg_audio_frame_t`

由 `gvfg_read_channel_audio_frame()` 填入，也是稍後傳給
`gvfg_release_channel_audio_frame()` 的 audio frame descriptor。

| 欄位                | 型別             | 說明                                        |
| ----------------- | -------------- | ----------------------------------------- |
| `data`            | `const void *` | 借用的 interleaved PCM；release 或 stop 後失效    |
| `data_size`       | `uint64_t`     | 此 frame 的有效 PCM byte 數                    |
| `sample_rate`     | `uint32_t`     | 每秒 sample 數                               |
| `channels`        | `uint32_t`     | interleaved PCM channel 數                 |
| `bits_per_sample` | `uint32_t`     | 每個 PCM sample 的 bit 數                     |
| `frame_id`        | `uint64_t`     | SDK 成功交付序號；每次 channel Start 從 1 重新開始      |
| `timestamp_ns`    | `uint64_t`     | SDK 交付時間，使用 `gvfg_get_clock_ns()` 的時鐘，與 video 相同 |

與 video 相同，每個 channel 同時只能持有一個 audio frame；release 以
`data + frame_id` 確認目前 held frame。

Video/audio 的 `timestamp_ns` 可在同一 process/session 內直接比較。它代表 SDK
交付時間，不代表訊號來源端產生 frame 的時間。時鐘是換算成奈秒的 `QueryPerformanceCounter()`，
見 `gvfg_get_clock_ns()`。

### 1.16 `gvfg_gpu_output_format_t`

| 成員                        | 值   | 說明                                                         |
| ------------------------- | ---:| ---------------------------------------------------------- |
| `GVFG_GPU_OUTPUT_BGRA8`   | 1   | DXGI `B8G8R8A8_UNORM` byte layout，alpha 為 255              |
| `GVFG_GPU_OUTPUT_RGB10A2` | 2   | DXGI `R10G10B10A2_UNORM` packed `uint32_t`，alpha 為 3       |
| `GVFG_GPU_OUTPUT_NV12`    | 3   | 8-bit BT.709 limited-range 4:2:0；Y plane 後接 interleaved UV |

### 1.17 `gvfg_gpu_output_buffer_t`

由 caller 建立並傳給 `gvfg_gpu_convert_to_buffer()`。

| 欄位             | 型別         | 說明                                              |
| -------------- | ---------- | ----------------------------------------------- |
| `data`         | `void *`   | Caller-owned destination buffer，不可為 NULL        |
| `data_size`    | `uint64_t` | Destination buffer 可用 byte 數                    |
| `row_bytes`    | `int`      | Destination stride；NV12 的 Y/UV plane 共用此 stride |
| `pixel_format` | `int`      | 要求的 `gvfg_gpu_output_format_t` 值                |

Caller 必須確認尺寸乘法沒有 overflow，並在 conversion 返回前保持 destination 有效。
呼叫流程見 [使用手冊：GPU 轉換範例](../GVFG_CUSTOMER_API.zh-TW.md#gpu-轉換範例)。

### 1.18 `gvfg_event_type_t`

| 成員                                | 值   | 說明                  |
| --------------------------------- | ---:| ------------------- |
| `GVFG_EVENT_UNKNOWN`              | 0   | 未知事件；正常流程不應依賴此值     |
| `GVFG_EVENT_VIDEO_FORMAT_CHANGED` | 1   | 輸入 video format 已變更 |
| `GVFG_EVENT_VIDEO_INPUT_PLUGIN`   | 2   | Video input 已連接     |
| `GVFG_EVENT_VIDEO_INPUT_UNPLUG`   | 3   | Video input 已中斷     |

SDK 會建立並管理完整的 channel event 集合；使用者透過 `gvfg_poll_channel_event()`
以 `gvfg_event_t.type` 接收。

### 1.19 `gvfg_handle`

```c
typedef struct gvfg_handle_t *gvfg_handle;
```

只能由 `gvfg_create()` 建立、由 `gvfg_destroy()` 銷毀；caller
不可取得、配置或修改其內部內容。

SDK 會記錄每個由 `gvfg_create()` 建立、尚未由 `gvfg_destroy()` 銷毀的 handle。函式收到其他值時，
例如已銷毀的 handle，或存放 handle 的變數位址，會回傳 `GVFG_EINVAL`，不會讀取該位址。
在 Python ctypes 中，請把參數宣告為 `ctypes.c_void_p`，並傳入 handle 本身。這項檢查不能取代
生命週期規則：其他執行緒仍在使用 handle 時，不可將它銷毀。

### 1.20 `gvfg_hdmi_info_t`

由 `gvfg_get_channel_hdmi_info()` 填入。

| 欄位                       | 型別         | 說明                                              |
| ------------------------ | ---------- | ----------------------------------------------- |
| `connected`              | `int`      | 非 0 表示 HDMI 視訊訊號已 lock                        |
| `width`、`height`        | `uint32_t` | 來源寬高，單位 pixel                                  |
| `fps`                    | `uint32_t` | 每秒幀數，例如 `60`                                    |
| `color_format`           | `uint32_t` | HDMI 色彩格式代碼                                     |
| `color_space`            | `uint32_t` | HDMI 色彩空間與範圍代碼                                  |
| `bit_depth`              | `uint32_t` | 來源位深；可與 DMA 輸出位深不同                             |
| `fps_name[24]`           | `char[24]` | `fps` 的十進位文字，不含單位，例如 `"60"`                     |
| `color_format_name[24]`  | `char[24]` | 例如 `RGB`、`YUV 4:2:2`、`YUV 4:4:4`、`YUV 4:2:0`；未知為 `Unknown` |
| `color_space_name[32]`   | `char[32]` | 例如 `YUV 709`、`BT.2020 RGB`、`RGB (Limited)`；未知為 `Unknown` |

### 1.21 `gvfg_hdmi_audio_info_t`

由 `gvfg_get_channel_hdmi_audio_info()` 填入。

| 欄位                          | 型別         | 說明                                         |
| --------------------------- | ---------- | ------------------------------------------ |
| `connected`                 | `int`      | 非 0 表示 HDMI 音訊訊號已 lock                     |
| `sample_frequency`          | `uint32_t` | HDMI 音訊取樣頻率代碼，不是 Hz 數值                      |
| `bits_per_sample`           | `uint32_t` | 每個 sample 的 bit 數                           |
| `channels`                  | `uint32_t` | 聲道數                                        |
| `format`                    | `uint32_t` | HDMI 音訊格式代碼                                |
| `sample_frequency_name[24]` | `char[24]` | 例如 `48 kHz`、`96 kHz`、`HBR`；未知為 `Unknown`   |
| `format_name[24]`           | `char[24]` | 例如 `Linear PCM`、`AC-3`、`Compressed Audio`；未知為 `Unknown` |

`connected == 0` 時只填數值欄位，兩個名稱欄位維持空字串。

### 1.22 `gvfg_chip_info_t`

由 `gvfg_get_chip_info()` 填入。

| 欄位             | 型別         | 說明                                     |
| -------------- | ---------- | -------------------------------------- |
| `version_date` | `uint32_t` | 晶片版本日期；以十六進位數字讀作 `YYYYMMDD`            |
| `version_time` | `uint32_t` | 晶片版本時間；以十六進位數字讀作 `HHMMSS`              |
| `version_name` | `char[24]` | 自 4.1 起。上述兩值解碼後的 `"YYYY-MM-DD HH:MM:SS"`；任一值不是有效日期或時間時為空字串 |

例如 `0x20261113`、`0x174645` 代表 `2026-11-13 17:46:45`，也就是 `version_name` 的內容。4.0 大小
（12 bytes）的結構仍會被接受，但不會取得 `version_name`。

### 1.23 輸入影像模式列舉

`gvfg_scan_t`：

| 成員                      | 值   | 說明                    |
| ----------------------- | ---:| --------------------- |
| `GVFG_SCAN_UNKNOWN`     | 0   | 輸入未回報 scan 類型        |
| `GVFG_SCAN_PROGRESSIVE` | 1   | 逐行掃描                  |
| `GVFG_SCAN_INTERLACED`  | 2   | 隔行掃描；不回報場序           |

`gvfg_input_chroma_t`：

| 成員                          | 值   | 說明          |
| --------------------------- | ---:| ----------- |
| `GVFG_INPUT_CHROMA_UNKNOWN` | 0   | 未回報         |
| `GVFG_INPUT_CHROMA_RGB`     | 1   | RGB         |
| `GVFG_INPUT_CHROMA_YUV_422` | 2   | YCbCr 4:2:2 |
| `GVFG_INPUT_CHROMA_YUV_444` | 3   | YCbCr 4:4:4 |
| `GVFG_INPUT_CHROMA_YUV_420` | 4   | YCbCr 4:2:0 |

`gvfg_colorimetry_t`：

| 成員                         | 值   | 說明                                    |
| -------------------------- | ---:| ------------------------------------- |
| `GVFG_COLORIMETRY_UNKNOWN` | 0   | 未回報，或為 RGB／Adobe colorimetry         |
| `GVFG_COLORIMETRY_BT601`   | 1   | ITU-R BT.601（含 xvYCC601、sYCC601、Adobe YCC601） |
| `GVFG_COLORIMETRY_BT709`   | 2   | ITU-R BT.709（含 xvYCC709）              |
| `GVFG_COLORIMETRY_BT2020`  | 3   | ITU-R BT.2020                         |

`gvfg_color_range_t`：

| 成員                         | 值   | 說明                    |
| -------------------------- | ---:| --------------------- |
| `GVFG_COLOR_RANGE_UNKNOWN` | 0   | 未回報，或為來源預設值          |
| `GVFG_COLOR_RANGE_LIMITED` | 1   | Limited（narrow／video）range |
| `GVFG_COLOR_RANGE_FULL`    | 2   | Full（PC）range         |

### 1.24 `gvfg_video_mode_t`

由 `gvfg_get_channel_video_mode()` 填入，也內嵌於 `gvfg_event_t`。欄位描述的是輸入訊號，
不代表板卡如何把 RGB 或 4:4:4 輸入轉成交付的 YUY2／Y210 payload。

| 欄位                | 型別         | 說明                                  |
| ----------------- | ---------- | ----------------------------------- |
| `connected`       | `int32_t`  | 非 0 表示輸入訊號已 lock                    |
| `video_interface` | `int32_t`  | `gvfg_video_interface_t`            |
| `width`、`height`  | `uint32_t` | 有效影像尺寸，單位 pixel；未知時為 0             |
| `frame_rate_num`  | `uint32_t` | 幀率分子，例如 `60000`；未知時為 0              |
| `frame_rate_den`  | `uint32_t` | 幀率分母，例如 `1001`；未知時為 0               |
| `scan`            | `int32_t`  | `gvfg_scan_t`                       |
| `chroma`          | `int32_t`  | `gvfg_input_chroma_t`               |
| `colorimetry`     | `int32_t`  | `gvfg_colorimetry_t`                |
| `range`           | `int32_t`  | `gvfg_color_range_t`                |
| `bit_depth`       | `uint32_t` | 輸入每分量位元數；未知時為 0                    |

欄位來源：

| 欄位            | SDI                                       | HDMI                                  |
| ------------- | ----------------------------------------- | ------------------------------------- |
| 幀率            | SDI 幀率代碼，例如 `30000/1001`                 | 整數幀率，`den = 1`；無法區分 59.94 Hz 與 60 Hz |
| `scan`        | 逐行或隔行                                     | `GVFG_SCAN_UNKNOWN`                   |
| `chroma`      | `GVFG_INPUT_CHROMA_YUV_422`               | HDMI color format 代碼                  |
| `colorimetry` | SMPTE 預設值：720 線以上為 BT.709，以下為 BT.601；不解析 ST 352 colorimetry | HDMI color space 代碼；RGB 與 Adobe RGB 回報 unknown |
| `range`       | Limited                                   | HDMI color space 代碼；default RGB 回報 unknown |
| `bit_depth`   | 10                                        | HDMI 輸入位深                             |

### 1.25 `gvfg_event_t`

由 `gvfg_poll_channel_event()` 填入。

| 欄位              | 型別                  | 說明                                         |
| --------------- | ------------------- | ------------------------------------------ |
| `type`          | `int32_t`           | `gvfg_event_type_t`                        |
| `timestamp_ns`  | `uint64_t`          | 事件放入 queue 的時間，使用 `gvfg_get_clock_ns()` 的時鐘 |
| `last_frame_id` | `uint64_t`          | 事件前最後交付的 video `frame_id`；沒有則為 0         |
| `mode`          | `gvfg_video_mode_t` | 事件後的輸入影像模式；固定為最後一個成員                  |

SDK 會在事件放入 queue 前更新 signal 與 video mode cache，因此在下一個事件之前，`mode` 與
`last_frame_id` 之後交付的 frame 一致。`GVFG_EVENT_VIDEO_INPUT_UNPLUG` 時 `mode.connected` 為 0。

## 2. GVFG API 函式

說明 `gvfg_capture.h` 的所有公開函式。

函式參數方向以 `[in]`、`[out]` 與 `[in, out]` 標示：`[in]` 由 caller 提供， `[out]` 由函式寫入，`[in, out]` 則同時包含 caller 必須先設定的輸入欄位與函式寫回的結果。

### 2.1 `gvfg_enumerate_devices`

```c
int gvfg_enumerate_devices(/* [in, out] */ gvfg_device_info_t *out_devices,
                           /* [in] */ int max_devices);
```

參數：

- `out_devices`：接收裝置資料的陣列；只查數量時傳 `NULL`。每個 entry 都要設定 `struct_size`；
  SDK 以 `out_devices[0].struct_size` 逐一走訪陣列。
- `max_devices`：陣列可容納的項目數；超過 `GVFG_MAX_DEVICES` 會被截斷。當
  `out_devices == NULL` 時應傳 0。

回傳值：有提供 output array 時為實際寫入數量；只查數量時為可用裝置數；沒有裝置
時為 0；`out_devices[0].struct_size` 無效時回傳 `GVFG_EINVAL`。除此之外此函式回傳數量，
不回傳 `gvfg_status_t`。

### 2.2 `gvfg_create`

```c
gvfg_status_t gvfg_create(/* [out] */ gvfg_handle *out_handle);
```

- `out_handle`：接收新 handle，不可為 NULL。
- 成功：`GVFG_OK`，handle 處於 closed 狀態。
- 失敗：`GVFG_EINVAL`（output pointer 為 NULL）。

### 2.3 `gvfg_destroy`

```c
gvfg_status_t gvfg_destroy(/* [in] */ gvfg_handle handle);
```

- `handle`：`gvfg_create()` 回傳的 handle；可為 NULL。
- 回傳：`GVFG_OK`。若仍在 running，SDK 會先停止。返回後 handle 不得再使用。
- `GVFG_EINVAL`：`handle` 不是有效的 handle，例如已經銷毀過。此時 SDK 不做任何事。

### 2.4 `gvfg_open_channel`

```c
gvfg_status_t gvfg_open_channel(/* [in] */ gvfg_handle handle,
                                /* [in] */ int device_index,
                                /* [in] */ int channel_index);
```

- `handle`：已建立的 session handle。
- `device_index`：`gvfg_enumerate_devices()` 結果中的 zero-based 陣列位置。
- `channel_index`：`GVFG_CHANNEL_0` 或 `GVFG_CHANNEL_1`。
- 可能回傳：`GVFG_OK`、`GVFG_EINVAL`、`GVFG_ENODEV`、`GVFG_ESTATE`、
  `GVFG_EBUSY`、`GVFG_EIO`。

對同一 handle 可分別 open CH0、CH1。已開啟任一 channel 後，不可使用同一 handle
切換至其他 device index。

### 2.5 `gvfg_get_channel_sdi_info`

```c
gvfg_status_t gvfg_get_channel_sdi_info(
    /* [in] */ gvfg_handle handle,
    /* [in] */ int channel_index,
    /* [out] */ gvfg_sdi_info_t *out_info);
```

- `handle`：已 open 指定 channel 的 session。
- `channel_index`：要查詢的 `GVFG_CHANNEL_0` 或 `GVFG_CHANNEL_1`。
- `out_info`：接收 SDI 詳細資訊，不可為 NULL。
- `GVFG_OK`：查詢成功。
- `GVFG_EINVAL`：handle 或 output pointer 為 NULL、`struct_size` 無效，或 channel index 無效。
- `GVFG_ESTATE`：指定 channel 尚未 open。
- 裝置查詢失敗時可能回傳 `GVFG_EIO`。

### 2.6 HDMI 輸入資訊、HDMI 音訊資訊與晶片版本

```c
gvfg_status_t gvfg_get_channel_hdmi_info(
    /* [in] */ gvfg_handle handle,
    /* [in] */ int channel_index,
    /* [out] */ gvfg_hdmi_info_t *out_info);
gvfg_status_t gvfg_get_channel_hdmi_audio_info(
    /* [in] */ gvfg_handle handle,
    /* [in] */ int channel_index,
    /* [out] */ gvfg_hdmi_audio_info_t *out_info);
gvfg_status_t gvfg_get_chip_info(
    /* [in] */ gvfg_handle handle,
    /* [out] */ gvfg_chip_info_t *out_info);
```

- 以 `gvfg_get_channel_signal_status()` 的 `video_interface` 選擇 SDI 或 HDMI 查詢。
- HDMI 視訊與 HDMI 音訊查詢要求指定 channel 已 open；欄位見第 1.20、1.21 節。
- 晶片版本屬於裝置，只需同一 handle 至少有一個 channel 已 open；欄位見第 1.22 節。
- `GVFG_EINVAL`：handle 或輸出指標為 NULL、`struct_size` 無效，或 channel index 無效。
- `GVFG_ESTATE`：查詢所需的 channel 尚未 open。
- 裝置查詢失敗時可能回傳 `GVFG_EIO` 或其他 `GVFG_E*` 狀態。
- 呼叫時輸出結構先被清零；只有回傳 `GVFG_OK` 時才可使用輸出資料。

```c
#include <stdio.h>
#include <gvfg_capture.h>

void print_chip_info(gvfg_handle handle)
{
    gvfg_chip_info_t info = {sizeof(gvfg_chip_info_t)};
    if (gvfg_get_chip_info(handle, &info) == GVFG_OK && info.version_name[0])
        printf("Chip version: %s\n", info.version_name); /* 例如 2026-11-13 17:46:45 */
}
```

### 2.7 Zero-copy mode selection

```c
gvfg_status_t gvfg_set_channel_zero_copy_enabled(/* [in] */ gvfg_handle handle,
                                                 /* [in] */ int channel,
                                                 /* [in] */ int enabled);
gvfg_status_t gvfg_get_channel_zero_copy_enabled(/* [in] */ gvfg_handle handle,
                                                 /* [in] */ int channel,
                                                 /* [out] */ int *out_enabled);
```

- `set` 只能在 `gvfg_create()` 後、指定 channel open 前呼叫。
- `enabled` 只接受 0（copy）或 1（zero-copy）；每個 channel 預設為 0。
- 指定 channel 已 open 時呼叫 `set` 會回傳 `GVFG_ESTATE`；不影響另一條 channel。
- `get` 可查詢指定 channel 的模式；`out_enabled` 不可為 NULL。
- Zero-copy mode 的 `frame.data` 是借用的 pointer；仍必須以相同 descriptor
  呼叫 `gvfg_release_channel_frame()`，且每個 channel 同時最多持有一張 frame。
- 此設定控制原生 frame 的擷取方式。OSD 等 SDK 處理可能交付 SDK-owned output
  buffer；caller 的 read／release 流程相同。

### 2.8 `gvfg_set_channel_video_format`

```c
gvfg_status_t gvfg_set_channel_video_format(/* [in] */ gvfg_handle handle,
                                            /* [in] */ int channel_index,
                                            /* [in] */ gvfg_pixel_format_t format);
```

- 支援 `GVFG_PIXFMT_YUY2` 與 `GVFG_PIXFMT_Y210`。
- Channel 必須已 open，且 capture 必須尚未 start 或已 stop。
- 同一 handle 同時只能有一個 channel 選擇 Y210；衝突的要求回傳 `GVFG_EBUSY`。
- YUY2 對應 8-bit color depth，Y210 對應 10-bit。

### 2.9 Audio capture selection and frame ownership

```c
gvfg_status_t gvfg_set_channel_audio_enabled(/* [in] */ gvfg_handle handle,
                                             /* [in] */ int channel_index,
                                             /* [in] */ int enabled);
gvfg_status_t gvfg_get_channel_audio_format(/* [in] */ gvfg_handle handle,
                                            /* [in] */ int channel_index,
                                            /* [out] */ gvfg_audio_format_t *out_format);
gvfg_status_t gvfg_read_channel_audio_frame(/* [in] */ gvfg_handle handle,
                                            /* [in] */ int channel_index,
                                            /* [out] */ gvfg_audio_frame_t *out_frame,
                                            /* [in] */ uint32_t timeout_ms);
gvfg_status_t gvfg_release_channel_audio_frame(/* [in] */ gvfg_handle handle,
                                               /* [in] */ int channel_index,
                                               /* [in] */ const gvfg_audio_frame_t *frame);
```

- 預設只擷取 video。CH0 可在 start 前用 `gvfg_set_channel_audio_enabled()`
  啟用 audio。
- `gvfg_start_channel()` 會依 audio enabled 狀態開始 video-only 或 video + audio capture。
- `gvfg_read_channel_audio_frame()` 取得下一個 PCM frame 並交付借用的
  descriptor。使用完成後必須呼叫 `gvfg_release_channel_audio_frame()`。
- 未 release 前再次 read 會回傳 `GVFG_ESTATE`。
- `out_frame` 為 NULL、`struct_size` 無效，或 release token 被修改時回傳 `GVFG_EINVAL`。
  每次呼叫前都要設定 `gvfg_audio_format_t` 與 `gvfg_audio_frame_t` 的 `struct_size`。
- `timeout_ms` 遵循其他 read API：`0` 不等待，`GVFG_TIMEOUT_INFINITE` 無限等待，
  超時回傳 `GVFG_ETIMEOUT`。
- Video 與 audio 應由不同 worker thread read；同一 channel 不可同時執行兩個
  audio read。
- Stop/close 後 descriptor 立即失效；要跨越 release/stop 保存 PCM 必須先複製。

### 2.10 `gvfg_start_channel`

```c
gvfg_status_t gvfg_start_channel(/* [in] */ gvfg_handle handle,
                                 /* [in] */ int channel_index);
```

- `handle`：已成功 open 的 session handle。
- `GVFG_OK`：開始擷取，或 channel 已經 running。
- `GVFG_EINVAL`：handle 為 NULL。
- `GVFG_ESTATE`：尚未 open 裝置。
- `GVFG_ETIMEOUT`：本次 Start 的即時 signal query 顯示沒有 lock；channel 不會進入 running。
- `GVFG_EBUSY`：裝置或 capture resource 正在使用中。
- `GVFG_EIO`：capture 啟動或 I/O 失敗。

Channel 從 stopped 開始新的 running session 時會執行一次新的 signal query，不沿用
停止前的 signal cache。對已 running 的 channel 再次呼叫 Start 會直接回傳 `GVFG_OK`，
不會重新查詢訊號。無訊號時 Application 應等待輸入恢復後再次呼叫 Start。

### 2.11 `gvfg_read_channel_frame`

```c
gvfg_status_t gvfg_read_channel_frame(/* [in] */ gvfg_handle handle,
                                      /* [in] */ int channel_index,
                                      /* [out] */ gvfg_frame_t *out_frame,
                                      /* [in] */ uint32_t timeout_ms);
```

- `handle`：running session。
- `out_frame`：接收 frame descriptor，不可為 NULL。每次呼叫前都要設定 `struct_size`：
  `gvfg_frame_t frame = {sizeof(gvfg_frame_t)};`。只清零會回傳 `GVFG_EINVAL`。
- `timeout_ms`：0 為 non-blocking；`GVFG_TIMEOUT_INFINITE` 為無限等待；其他值為毫秒。
- `GVFG_OK`：成功取得 frame，caller 現在持有一個必須 release 的 token。
- `GVFG_EINVAL`：handle 或 output pointer 為 NULL，或 `struct_size` 無效。
- `GVFG_ESTATE`：未 running、已有 held frame、已有另一個 read，或 read 期間被 stop（包含 stop 後又重新 start；此時不會交出 stop 前的 frame）。
- `GVFG_ETIMEOUT`：期限內沒有 frame。
- `GVFG_EBUSY` 表示 capture resource 正在使用中；`GVFG_EIO` 表示 capture 或 I/O 失敗；
  `GVFG_ENOTSUP` 表示 SDK 不支援該格式。

只有回傳 `GVFG_OK` 時才可使用 `out_frame`。其他狀態下不要讀取 `out_frame->data`，
也沒有 frame 需要 release。

Copy mode 與 zero-copy mode 都會回傳借用的 frame buffer。兩者的 pointer 都只保證
有效到對應的 `gvfg_release_channel_frame()`。

### 2.12 `gvfg_release_channel_frame`

```c
gvfg_status_t gvfg_release_channel_frame(/* [in] */ gvfg_handle handle,
                                         /* [in] */ int channel_index,
                                         /* [in] */ const gvfg_frame_t *frame);
```

- `handle`：取得該 frame 的同一個 handle。
- `frame`：`gvfg_read_channel_frame()` 原封不動回傳的完整 descriptor。
- `GVFG_OK`：成功歸還 frame。
- 即使輸入訊號在持有 frame 期間中斷，application 仍應對原本成功取得的 frame
  呼叫一次 release。
- `GVFG_EINVAL`：NULL、`struct_size` 無效，或 token 內容與 held frame 不符。
- `GVFG_ESTATE`：channel 未開啟，或目前沒有可 release 的 held frame。

### 2.13 `gvfg_gpu_convert_to_buffer`

```c
gvfg_status_t gvfg_gpu_convert_to_buffer(
    /* [in] */ const gvfg_frame_t *source,
    /* [in] */ const gvfg_gpu_output_buffer_t *output);
```

- `source`：有效的 YUY2/Y210 frame；若來自 read，必須尚未 release。
- `output`：caller 填好的 destination descriptor。
- `GVFG_OK`：同步轉換及 copy 完成。
- `GVFG_EINVAL`：NULL、尺寸、stride、buffer size、奇偶尺寸或 overflow 錯誤。
- `GVFG_ENOTSUP`：input/output format 不支援。
- `GVFG_EIO`：D3D/GPU resource、dispatch 或 readback 失敗。

### 2.14 `gvfg_gpu_convert_to_bgra8`

```c
gvfg_status_t gvfg_gpu_convert_to_bgra8(
    /* [in] */ const gvfg_frame_t *source,
    /* [out] */ void *destination,
    /* [in] */ uint64_t destination_size,
    /* [in] */ int row_bytes);
```

- `source`：有效且尚未 release 的 YUY2/Y210 frame。
- `destination`：caller-owned BGRA8 buffer。
- `destination_size`：buffer byte 數，至少 `row_bytes * source->height`。
- `row_bytes`：destination stride，至少 `source->width * 4`。
- 回傳狀態與通用 GPU conversion 相同。

### 2.15 `gvfg_gpu_convert_to_rgb10a2`

```c
gvfg_status_t gvfg_gpu_convert_to_rgb10a2(
    /* [in] */ const gvfg_frame_t *source,
    /* [out] */ void *destination,
    /* [in] */ uint64_t destination_size,
    /* [in] */ int row_bytes);
```

參數與 BGRA8 wrapper 相同，但 destination layout 是 packed RGB10A2；每列仍至少
`source->width * 4` bytes。回傳狀態與通用 GPU conversion 相同。

### 2.16 `gvfg_gpu_convert_to_nv12`

```c
gvfg_status_t gvfg_gpu_convert_to_nv12(
    /* [in] */ const gvfg_frame_t *source,
    /* [out] */ void *destination,
    /* [in] */ uint64_t destination_size,
    /* [in] */ int row_bytes);
```

- `source`：有效且尚未 release 的 YUY2/Y210 frame；width、height 必須為偶數。
- `destination`：caller-owned NV12 buffer。
- `destination_size`：至少 `row_bytes * (height + height / 2)`。
- `row_bytes`：Y 與 UV plane 共用的 stride，至少為 `width`。
- 回傳狀態與通用 GPU conversion 相同。

### 2.17 `gvfg_poll_channel_event`

```c
gvfg_status_t gvfg_poll_channel_event(/* [in] */ gvfg_handle handle,
                                      /* [in] */ int channel_index,
                                      /* [in, out] */ gvfg_event_t *out_event,
                                      /* [in] */ uint32_t timeout_ms);
```

- `handle`：running session。
- `out_event`：接收一個 `gvfg_event_t`，不可為 NULL，且須設定 `struct_size`。只有回傳 `GVFG_OK`
  時才會寫入。
- `timeout_ms`：規則與 read 相同。
- `GVFG_OK`：成功取出一個事件。
- `GVFG_EINVAL`：handle 或 output pointer 為 NULL，或 `struct_size` 無效。
- `GVFG_ESTATE`：未 running，或等待時被 stop。
- `GVFG_ETIMEOUT`：期限內沒有事件。

每個 channel 的 queue 保留最新 64 個事件，滿了會丟棄較舊的事件；start 與 stop 會清空 queue。

### 2.17a `gvfg_get_channel_event_wait_handle`

```c
gvfg_status_t gvfg_get_channel_event_wait_handle(/* [in] */ gvfg_handle handle,
                                                 /* [in] */ int channel_index,
                                                 /* [out] */ void **out_wait_handle);
```

- `out_wait_handle`：接收 Win32 `HANDLE`（型別為 `void *`），是一個 manual-reset event，在該
  channel 的事件 queue 至少有一個事件時處於 signaled。
- `GVFG_OK`：成功。
- `GVFG_EINVAL`：handle 或 `out_wait_handle` 為 NULL。
- `GVFG_ESTATE`：指定 channel 尚未 open。
- `GVFG_EIO`：SDK 無法建立 event。

以 `WaitForSingleObject()` 或 `WaitForMultipleObjects()` 等待此 handle，再以
`gvfg_poll_channel_event(handle, channel, &event, 0)` 取完 queue，直到回傳 `GVFG_ETIMEOUT` 或
`GVFG_ESTATE`。Handle 由 SDK 擁有：不可關閉、set 或 reset；有效到 `gvfg_destroy()`，queue 為空時
（包括 stop 之後）不會處於 signaled。

### 2.18 `gvfg_stop`

```c
gvfg_status_t gvfg_stop(/* [in] */ gvfg_handle handle);
```

- `handle`：session handle，不可為 NULL。
- `GVFG_OK`：成功；已經 stopped 也視為成功。
- `GVFG_EINVAL`：handle 為 NULL。

此函式會停止 capture、喚醒等待中的 read/poll，並使未 release frame 失效。

### 2.19 `gvfg_stop_channel`

```c
gvfg_status_t gvfg_stop_channel(/* [in] */ gvfg_handle handle,
                                /* [in] */ int channel_index);
```

- 只停止指定 channel；`gvfg_stop()` 會停止同一 handle 已開啟的所有 channel。
- 尚未 open 的 channel 回傳 `GVFG_ESTATE`。

### 2.20 `gvfg_get_channel_signal_status`

```c
gvfg_status_t gvfg_get_channel_signal_status(
    /* [in] */ gvfg_handle handle,
    /* [in] */ int channel_index,
    /* [out] */ gvfg_signal_status_t *out_status);
```

- `handle`：已 open 的 session。
- `out_status`：接收 signal status，不可為 NULL。
- `GVFG_OK`：查詢成功；沒有訊號時仍成功，但 `connected == 0`。
- `GVFG_EINVAL`：handle 或 output pointer 為 NULL，或 `struct_size` 無效。
- `GVFG_ESTATE`：尚未 open 裝置。
- Capture I/O 失敗時可能回傳 `GVFG_EIO`。

Channel 尚未 running 時，此 API 會更新目前的 signal status；running 期間回傳最近一次
觀察到的狀態。Format changed、input plug-in 與 input unplug event 發生後，後續查詢會
反映更新後的狀態。

### 2.20a `gvfg_get_channel_video_mode`

```c
gvfg_status_t gvfg_get_channel_video_mode(
    /* [in] */ gvfg_handle handle,
    /* [in] */ int channel_index,
    /* [in, out] */ gvfg_video_mode_t *out_mode);
```

- `out_mode`：接收輸入影像模式，不可為 NULL，且須設定 `struct_size`。
- `GVFG_OK`：查詢成功；沒有訊號時仍成功，但 `connected == 0`。
- `GVFG_EINVAL`：handle 或 output pointer 為 NULL，或 `struct_size` 無效。
- `GVFG_ESTATE`：指定 channel 尚未 open。
- `GVFG_ETIMEOUT`：訊號變更後 cache 正在更新。
- Capture I/O 失敗時可能回傳 `GVFG_EIO`。

Start 前此 API 會查詢 capture backend；running 期間回傳 SDK cache。Cache 在 start 時，以及處理每個
format changed、input plug-in 或 input unplug event 並放入 queue 之前更新。SDI 或 HDMI 輸入查詢
失敗時，呼叫仍會成功，但幀率與色彩欄位維持未知。各欄位來源見
[1.24 `gvfg_video_mode_t`](#124-gvfg_video_mode_t)。

### 2.21 `gvfg_get_channel_runtime_info`

```c
gvfg_status_t gvfg_get_channel_runtime_info(
    /* [in] */ gvfg_handle handle,
    /* [in] */ int channel_index,
    /* [out] */ gvfg_runtime_info_t *out_info);
```

- `handle`：已 open 或 running 的 session。
- `out_info`：接收 runtime statistics，不可為 NULL。
- `GVFG_OK`：查詢成功。
- `GVFG_EINVAL`：handle 或 output pointer 為 NULL，或 `struct_size` 無效。
- `GVFG_ESTATE`：指定 channel 尚未 open。

### 2.22 `gvfg_get_version`／`gvfg_get_gigabyte_lib_version`

```c
const char *gvfg_get_version(void);
const char *gvfg_get_gigabyte_lib_version(void);
```

- 回傳目前實際載入的 GVFG runtime DLL 版本，例如 `"4.1.0"`。
- 回傳值是靜態 null-terminated 字串，caller 不可 free。
- 可用於 log、問題回報，以及確認 header、DLL 是否來自同一版本。
- `gvfg_get_gigabyte_lib_version()` 回傳編譯進目前 runtime 的 GigabyteLib 版本常數，
  不是執行時查詢的 driver／FPGA 版本；同樣是靜態字串，不需要 handle，也不可 free。

### 2.22a `gvfg_get_api_version`／`gvfg_get_clock_ns`

```c
uint32_t gvfg_get_api_version(void);
uint64_t gvfg_get_clock_ns(void);
```

- `gvfg_get_api_version()` 回傳目前載入的 `gvfg.dll` 的 API 版本，以 `GVFG_MAKE_API_VERSION()`
  編碼。呼叫其他函式前，先以 `GVFG_API_VERSION_GET_MAJOR()` 取出主版本並與
  `GVFG_API_VERSION_MAJOR` 比較；主版本不同代表標頭、import library 與 DLL 不是同一組。
- `gvfg_get_clock_ns()` 回傳所有 `timestamp_ns` 使用的時鐘目前時間。此時鐘是換算成奈秒的
  `QueryPerformanceCounter()`：
  `ns = (qpc / qpf) * 1000000000 + (qpc % qpf) * 1000000000 / qpf`，其中 `qpf` 為
  `QueryPerformanceFrequency()`。在 MSVC 建置中與 `std::chrono::steady_clock` 數值相同。
- 兩者都不需要 handle。

### 2.23 `gvfg_pixel_format_name`

```c
const char *gvfg_pixel_format_name(/* [in] */ int pixel_format);
```

- `pixel_format`：`gvfg_pixel_format_t` 或其他整數值。
- 回傳：靜態英文字串 `"YUY2"`、`"Y210"` 或 `"UNKNOWN"`。Caller 不可 free。

### 2.23a 列舉顯示名稱

```c
const char *gvfg_event_type_name(/* [in] */ int event_type);
const char *gvfg_video_interface_name(/* [in] */ int video_interface);
const char *gvfg_scan_name(/* [in] */ int scan);
const char *gvfg_input_chroma_name(/* [in] */ int chroma);
const char *gvfg_colorimetry_name(/* [in] */ int colorimetry);
const char *gvfg_color_range_name(/* [in] */ int range);
```

自 4.1 起提供。每個函式回傳供 UI 與 log 使用的靜態英文顯示名稱，caller 不可 free。列舉範圍外的值
以及各列舉的 `*_UNKNOWN` 成員都回傳 `"Unknown"`。

| 函式 | 列舉 | 名稱 |
| --- | --- | --- |
| `gvfg_event_type_name` | `gvfg_event_type_t` | `"Video format changed"`、`"Video input plugged in"`、`"Video input unplugged"` |
| `gvfg_video_interface_name` | `gvfg_video_interface_t` | `"SDI"`、`"HDMI"` |
| `gvfg_scan_name` | `gvfg_scan_t` | `"Progressive"`、`"Interlaced"` |
| `gvfg_input_chroma_name` | `gvfg_input_chroma_t` | `"RGB"`、`"YUV 4:2:2"`、`"YUV 4:4:4"`、`"YUV 4:2:0"` |
| `gvfg_colorimetry_name` | `gvfg_colorimetry_t` | `"BT.601"`、`"BT.709"`、`"BT.2020"` |
| `gvfg_color_range_name` | `gvfg_color_range_t` | `"Limited"`、`"Full"` |

4.1 之前的 DLL 沒有這些函式；應用程式可能載入舊 DLL 時，請先檢查 `gvfg_get_api_version()`。

```c
gvfg_event_t ev = {sizeof(gvfg_event_t)};
if (gvfg_poll_channel_event(handle, GVFG_CHANNEL_0, &ev, 0) == GVFG_OK)
    printf("%s: %s %ux%u %s\n", gvfg_event_type_name(ev.type),
           gvfg_video_interface_name(ev.mode.video_interface),
           ev.mode.width, ev.mode.height, gvfg_scan_name(ev.mode.scan));
```

### 2.24 `gvfg_strerror`

```c
const char *gvfg_strerror(/* [in] */ gvfg_status_t status);
```

- `status`：任一 GVFG status code。
- 回傳：靜態、null-terminated 英文說明字串；未知值回傳 unknown 類型說明。
  Caller 不可 free。

### 2.25 `gvfg_get_channel_last_sdk_error_detail`

```c
gvfg_status_t gvfg_get_channel_last_sdk_error_detail(/* [in] */ gvfg_handle handle,
                                                     /* [in] */ int channel_index,
                                                     /* [out] */ char *out_message,
                                                     /* [in] */ uint32_t out_message_size);
```

此函式提供公開 `GVFG_E*` 失敗狀態的補充說明。回傳內容只描述應用程式可採取行動的
公開錯誤資訊。

- 複製指定 channel 最近一次 fault 或被拒絕操作的 UTF-8 詳細說明；即使該 channel open 失敗仍可查詢。
- `gvfg_read_channel_frame()`／`gvfg_poll_channel_event()` 的 timeout、non-blocking 無資料，
  以及正常 stop 喚醒 waiter 都不會覆寫此內容。
- 每次呼叫 `gvfg_start_channel()` 時會清除先前保存的錯誤說明。
- 同一 channel 若被多執行緒同時操作，內容可能被後續錯誤覆蓋；應在失敗後立即取得。
- 結構參數造成的 `GVFG_EINVAL` 會指出參數名稱，並說明是 NULL 還是 `struct_size` 太小，例如
  `out_frame->struct_size is 0, expected at least 80; set it to sizeof(gvfg_frame_t) before the call`。
- `GVFG_EINVAL`：handle/message 為 NULL、channel index 無效，或 buffer size 為 0。
- `handle` 不是有效的 handle 時，回傳 `GVFG_EINVAL`；buffer 有效的話，會在其中寫入 handle 被拒絕的原因。

## 3. OSD API

OSD 定義在 `gvfg_osd.h`（已包含 `gvfg_capture.h`），由 `gvfg_osd.dll` 匯出，回傳 Capture 的
`gvfg_status_t`。使用時連結 `gvfg_osd.lib`（MinGW 使用 `libgvfg_osd.dll.a`），並隨應用程式部署
同一次 SDK 建置的 `gvfg_osd.dll` 與 `gvfg.dll`。一般擷取只需連結 `gvfg.dll` 對應的 import library。

### 3.1 OSD 常數與型別

| 常數 | 值 | 說明 |
|---|---:|---|
| `GVFG_OSD_MAX_TEXT_CHARACTERS` | 32 | 每組 OSD 可列印 ASCII 字元數上限 |
| `GVFG_OSD_SLOT_COUNT` | 2 | 每個 channel 的獨立 OSD 組數 |

```c
typedef struct gvfg_channel_osd_config_t {
    const char *text;
    const char *font_family;
    uint32_t font_size_px;
    uint32_t color_rgb;
    int32_t x;
    int32_t y;
} gvfg_channel_osd_config_t;

typedef struct gvfg_osd_font_list_t {
    uint32_t count;
    const char *const *names;
} gvfg_osd_font_list_t;

typedef struct gvfg_osd_bitmap_t {
    const uint8_t *data;
    uint64_t data_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
} gvfg_osd_bitmap_t;
```

`text` 為 NUL 結尾的 1–32 字元可列印 ASCII；`font_family` 為 NUL 結尾的 UTF-8
已安裝字型家族名稱。Set 返回前複製兩個字串。
`font_size_px` 必須非零；`color_rgb` 為 `0x00RRGGBB`；`x/y` 是文字框左上角影像座標。
字型清單由 SDK 管理，客戶不能修改或 free，使用期限見第 3.3 節。
`gvfg_osd_bitmap_t` 的 `data` 由 SDK 擁有，`data_size` 為 `stride * height`，`stride` 為 `width * 4`；
有效期限見第 3.4 節。

### 3.2 `gvfg_measure_osd_text`

```c
gvfg_status_t gvfg_measure_osd_text(
    /* [in] */ const gvfg_channel_osd_config_t *config,
    /* [out] */ uint32_t *out_width,
    /* [out] */ uint32_t *out_height);
```

不需要 capture handle 或裝置；使用與繪製相同的文字、字型及大小，忽略位置及顏色。
輸出為保守完整文字框，包含 overhang 與四邊各一 pixel 安全邊；失敗時輸出歸零。
字型不存在或輸入無效時回傳 `GVFG_EINVAL`。

### 3.3 OSD 字型、設定、顯示／隱藏與清除

```c
gvfg_status_t gvfg_get_osd_fonts(/* [out] */ gvfg_osd_font_list_t *out_list);
gvfg_status_t gvfg_set_channel_osd(
    gvfg_handle handle, int channel_index, uint32_t osd_index,
    const gvfg_channel_osd_config_t *config);
gvfg_status_t gvfg_set_channel_osd_visible(
    gvfg_handle handle, int channel_index, uint32_t osd_index, int visible);
gvfg_status_t gvfg_clear_channel_osd(
    gvfg_handle handle, int channel_index, uint32_t osd_index);
```

| 項目 | 契約 |
|---|---|
| channel／組別 | Set、visibility、Clear 要求 channel 已 open；`osd_index` 為 0 或 1，重疊時 1 在上方 |
| `gvfg_get_osd_fonts()` | 不需要 handle；每次重新檢查 Windows 已安裝字型。成功時回傳 `count` 與 UTF-8 `names`，失敗時清單為空 |
| 清單所有權 | SDK 擁有陣列及字串，caller 不可修改或 free；有效到下一次清單查詢（含失敗呼叫）或 DLL 卸載。長期保存需自行複製；查詢及讀取須由 caller 序列化 |
| `gvfg_set_channel_osd()` | 設定並顯示一組，返回前複製文字與字型名稱，套用到後續 frame；失敗保留原設定 |
| 文字／字型 | `text` 為 NUL 結尾的 1–32 個 ASCII 0x20–0x7e；`font_family` 為 NUL 結尾的 UTF-8 已安裝家族名稱。不接受缺少的字型或無效 UTF-8 |
| 字級／顏色 | `font_size_px` 是非零 em 大小，不等於字形實際墨色高度；normal weight/style/stretch。`color_rgb` 為 0x00RRGGBB，輸出為 BT.709 limited range |
| 位置／尺寸 | `x/y` 為保守量測文字框左上角，會限制在影像內。框太大時只暫停該組；設定或影像尺寸改變後可恢復，不縮字、截字或換行 |
| `gvfg_set_channel_osd_visible()` | `visible` 只接受 0／1；隱藏保留設定，顯示不必重新 Set。顯示未設定或已清除的組別回傳 `GVFG_ESTATE` |
| `gvfg_clear_channel_osd()` | 停用並清除指定組別；之後須重新 Set，不影響另一組 |
| 設定生命週期 | `gvfg_destroy()` 後不保留設定；應用程式自行保存需要還原的內容 |

- `GVFG_OK`：呼叫成功；不代表已交付的舊 frame 會改變。
- `GVFG_EINVAL`：NULL pointer、無效字串／字型／字號／組別／visibility 等參數錯誤。
- `GVFG_ESTATE`：channel 未 open，或要求顯示未設定的組別。
- `GVFG_EIO`：量測、配置或其他處理失敗。

完整呼叫流程與程式範例見
[使用手冊：OSD 呼叫範例](../GVFG_CUSTOMER_API.zh-TW.md#osd-呼叫範例)。

### 3.4 `gvfg_render_osd_frame_bgra`

```c
gvfg_status_t gvfg_render_osd_frame_bgra(
    /* [in] */ uint32_t video_width,
    /* [in] */ uint32_t video_height,
    /* [in] */ const gvfg_channel_osd_config_t *slot0,
    /* [in] */ const gvfg_channel_osd_config_t *slot1,
    /* [out] */ gvfg_osd_bitmap_t *out_bitmap);
```

產生一張與影像同尺寸、透明背景的 OSD 疊圖，供 FPGA 或其他元件自行疊合。

- 不需要 capture handle；`video_width`／`video_height` 是目標影像尺寸（pixel）。
- 輸出為 top-down BGRA8888、premultiplied alpha，`stride = width * 4`，不含任何影像 pixel。
- `slot0`／`slot1` 傳 NULL 表示該組不顯示；兩者皆 NULL 時輸出全透明。slot 1 疊在 slot 0 上方。
- `x/y` 為影像座標並限制在影像內；文字框大於影像時略過該組。
- 輸出資料有效到同一執行緒下一次呼叫此函式（含失敗）、執行緒結束或 DLL 卸載；非同步傳輸前須先複製。
- `GVFG_EINVAL`：參數或尺寸無效（包含總 byte 數超過 `UINT32_MAX`）。
- `GVFG_EIO`：配置或繪製失敗。失敗時輸出為空。
- 此函式不影響通道上的 GPU OSD。

## 4. Playback 使用的影像型別

以下型別直接定義於 `gvfg_playback.h`，使用端不需額外的後端標頭。
此標頭包含 Playback 的公開型別與操作函式；本節介紹影像型別，播放操作見第 5 節。

### 4.1 Preview 型別

本節說明 Playback 使用的資料型別；操作函式與錯誤碼見第 5 節。

`gvfg_preview_pixel_format_t`：

| 成員                           | 值   | 說明                                             |
| ---------------------------- | ---:| ---------------------------------------------- |
| `GVFG_PREVIEW_PIXFMT_YUY2`   | 1   | Packed 8-bit YUV 4:2:2，Y0 U0 Y1 V0；與 `GVFG_PIXFMT_YUY2` 數值相同 |
| `GVFG_PREVIEW_PIXFMT_Y210`   | 2   | Packed 10-bit YUV 4:2:2，16-bit containers |
| `GVFG_PREVIEW_PIXFMT_GRAY16` | 4   | 每 pixel 一個 16-bit unsigned grayscale component |
| `GVFG_PREVIEW_PIXFMT_RGBA16` | 5   | 每 pixel 四個 16-bit UNORM component：R、G、B、A      |
| `GVFG_PREVIEW_PIXFMT_DICOM_YBR_FULL_422` | 6 | 每 pixel pair 四個 16-bit words：Y0、Y1、Cb、Cr，數值依 bit_depth 靠右對齊 |

`gvfg_preview_frame_t`：

| 欄位                 | 說明                                                     |
| ------------------ | ------------------------------------------------------ |
| `data`、`data_size` | Caller-owned frame pointer 與 byte 數                    |
| `width`、`height`   | Frame pixel 尺寸                                         |
| `pixel_format`     | `gvfg_preview_pixel_format_t`                          |
| `bit_depth`        | Frame bit depth                                        |
| `row_bytes`        | Source row stride，通常對應 `gvfg_frame_t.row_stride_bytes` |
| `frame_id`         | Frame 識別值，通常對應 `gvfg_frame_t.frame_id`                 |

`gvfg_preview_info_t`：

| 欄位                           | 說明                             |
| ---------------------------- | ------------------------------ |
| `active`                     | 非 0 表示 preview pipeline 已啟用    |
| `width`、`height`、`bit_depth` | 最近使用的 frame 資訊                 |
| `pixel_format[32]`           | Null-terminated 格式名稱           |
| `adapter_name[160]`          | Null-terminated D3D adapter 名稱 |
| `adapter_index`              | 使用的 adapter 索引                 |

`gvfg_preview_stats_t`：

| 欄位                 | 說明                                   |
| ------------------ | ------------------------------------ |
| `present_fps`      | 最近五秒成功 Present 的速率                   |
| `presented_frames` | 成功 Present 的累積 frame 數               |
| `skipped_presents` | 預覽端略過呈現的累積數；不是 Capture 或錄影掉格總數 |

## 5. 統一 Playback API

公開標頭為 `gvfg_playback.h`，連結 `gvfg_playback.lib`、部署 `gvfg_playback.dll`。
MinGW 使用 `libgvfg_playback.dll.a`。

`gvfg_playback` 是 opaque handle。`config.struct_size` 須設為 config 結構大小；
可先呼叫 `gvfg_playback_default_config()` 填好預設值。
音訊格式 `gvfg_audio_playback_format_t` 包含 sample_rate、channels、bits_per_sample，
目前支援 signed interleaved PCM16。

| 函式 | 行為 |
|---|---|
| `gvfg_playback_default_config(config)` | 預設影音模式、External master、100 ms preroll、48 kHz stereo PCM16 |
| `gvfg_playback_create(out)` | 建立 handle，不啟動輸出 |
| `gvfg_playback_attach_window(p, hwnd)` | 設定 HWND；NULL 表示無畫面輸出但仍消耗影像時間軸 |
| `gvfg_playback_start(p, config)` | 啟動選定的純影像、純音訊或影音模式 |
| `gvfg_playback_submit_video(p, frame)` | 複製影像與 timestamp，排入共用播放佇列 |
| `gvfg_playback_submit_audio(p, pcm, bytes, timestamp_ns)` | 複製 PCM，以 SDK 交付時間建立來源 sample 時間軸 |
| `gvfg_playback_present_image(p, image)` | 停止狀態、已綁定 HWND 時同步顯示單張影像，不需 start 或 PTS；未實際 Present 時回傳 EOUTPUT |
| `gvfg_playback_enable_audio_reconnect(p)` | start 前選用；影音模式音訊輸出失效後，自動重試 Windows 預設輸出裝置 |
| `gvfg_playback_set_volume(p, gain)` | PCM16 軟體音量，範圍 0.0 到 2.0 |
| `gvfg_playback_set_sync_enabled(p, enabled)` | 0 為各自播放且不自動恢復同步；1 為啟用同步，預設 1 |
| `gvfg_playback_reset_timeline(p)` | 丟棄待播資料，使用原設定重新建立時間軸 |
| `gvfg_playback_stop(p)` | 停止播放並丟棄待播資料，可重複呼叫 |
| `gvfg_playback_destroy(p)` | 停止並銷毀，NULL 可安全忽略 |
| `gvfg_playback_get_preview_info(p, info)` | 影像輸出資訊 |
| `gvfg_playback_get_preview_stats(p, stats)` | GPU／呈現統計 |
| `gvfg_playback_set_signal_connected(p, connected)` | UI 執行緒轉交訊號狀態：0 顯示 helper 內建 NO SIGNAL 圖卡，1 隱藏 |
| `gvfg_playback_strerror(status)` | 靜態英文錯誤字串，不可 free |

狀態碼為 OK、EINVAL、ESTATE、EOUTPUT、EQUEUE_FULL、EDISCONTINUITY、EAUDIO；
queue 壓力會自動降級並略過過期資料，不要求 caller 因此停止擷取。
預覽可能略過過時影格；成功提交不保證每張影像都實際顯示。
音訊及獨立錄影不受此預覽策略影響。
submit 返回後 caller 可立即釋放 SDK frame；present_image 則須保留資料到函式返回。
控制操作（含 present_image）須由 caller 序列化；可由獨立影音 producer 併行 submit。
stop/reset 是取消，不是無損 EOS drain。

完整使用流程與可編譯的提交範例見
[統一影音播放使用手冊](../GVFG_PLAYBACK_API.zh-TW.md)。

### 5.1 `gvfg_playback_config_t`

先呼叫 `gvfg_playback_default_config(&config)`，不需要自行填 struct_size。
start 會複製設定；只接受停止狀態的 handle，不會代替 caller 停掉既有播放。
一般使用者保留 `max_video_frames`、`max_audio_ms`、`max_video_bytes` 的預設值即可；這三項是進階容量上限，僅在有明確記憶體或待播容量需求時調整，不代表固定播放延遲。

| 欄位 | 預設值 | 限制與語意 |
|---|---|---|
| `struct_size` | `sizeof(gvfg_playback_config_t)` | 必須等於目前完整結構大小 |
| `mode` | `GVFG_PLAYBACK_AUDIO_VIDEO` | Video-only=1、Audio-only=2、Audio-video=3 |
| `master` | `GVFG_PLAYBACK_MASTER_EXTERNAL` | External=0、Audio=1、Video=2；純影像強制 External，純音訊強制 Audio |
| `audio_format.sample_rate` | 48000 | 啟用音訊時為 1～384000 Hz；通過參數檢查不代表 Windows 裝置一定支援 |
| `audio_format.channels` | 2 | 啟用音訊時為 1～32 |
| `audio_format.bits_per_sample` | 16 | 啟用音訊時必須為 16，signed interleaved PCM |
| `preroll_ms` | 100 | 1～1000 ms；啟用串流需要的初始／重新緩衝覆蓋範圍 |
| `max_video_frames` | 32 | 1～600，待播影像張數上限；純音訊仍須填合法值 |
| `max_audio_ms` | 1000 | 不小於 preroll_ms，且不超過 10000；包括共用 queue 與輸出端待播量 |
| `max_video_bytes` | 256 MiB | 必須大於 0；包括待播與正在處理的影像 |

External／Audio master 的預覽允許過期退休與 GPU-busy 略過，不是逐幀無損輸出。
Video master 不啟用自動過期退休；有限緩衝也不保證在輸出速度不足時永久接收所有 frame。
選擇模式不會改變 Capture SDK 的啟用設定；Capture 的 audio enable 仍由 caller 管理。

### 5.2 `gvfg_playback_video_frame_t`

| 欄位 | 意義 |
|---|---|
| `image` | `gvfg_preview_frame_t`；資料指標、可用 bytes、尺寸、格式、有效 bit depth、row stride、frame ID |
| `timestamp_ns` | 來源共同單調時間軸的交付奈秒值；非 0、各路嚴格遞增、不超過 INT64_MAX |

image 支援 YUY2、Y210、GRAY16、RGBA16、DICOM YBR_FULL_422，以
`GVFG_PREVIEW_PIXFMT_*` 指定。Capture 的 `GVFG_PIXFMT_*` 必須明確對應，不能直接複製 enum 整數。
`data_size` 至少覆蓋 `row_bytes * height`；row_bytes 須足夠容納一列指定格式：

| 格式 | `row_bytes` 下限 |
|---|---|
| YUY2 | `((width + 1) / 2) * 4`；奇數寬度也須容納完整的 4-byte macropixel |
| Y210 | `width * 4` |
| GRAY16 | `width * 2` |
| RGBA16 | `width * 8` |
| DICOM YBR_FULL_422 | `((width + 1) / 2) * 8` |

submit 會複製實際影像列範圍，frame ID 僅作身分／統計資訊，不用來計算 PTS。
影像各欄位與格式 layout 詳見第 4 節。

### 5.3 `gvfg_playback_submit_audio()` 的輸入

| 參數 | 契約 |
|---|---|
| `p` | 已 start 且啟用音訊的 handle |
| `pcm` | 非 NULL 的 signed interleaved PCM16，返回前保持有效 |
| `bytes` | 大於 0，對齊 channels × 2，每包最多 100 ms |
| `timestamp_ns` | 同一來源時鐘域的 SDK delivery time；須大於包長、非 0、嚴格遞增且不超過 INT64_MAX |

第一包來源起點估為 timestamp 減去包長；後續維持連續的 sample 時間軸，
平滑追蹤與交付時鐘的長期偏差。相鄰 delivery timestamp 的間隔若超過 250 ms 加上本包包長，
會進入獨立播放並建立新的音訊映射；不會因此停止擷取。重複或倒退的時間仍會回報 EDISCONTINUITY。
這些規則不會提供硬體擷取時間、漏 sample 數或絕對聲學延遲。

### 5.4 狀態碼

| 值 | 名稱 | caller 處理 |
|---:|---|---|
| 0 | `GVFG_PLAYBACK_OK` | 操作成功；submit 成功表示接受，不表示已呈現 |
| -1 | `GVFG_PLAYBACK_EINVAL` | 修正 NULL、格式、尺寸、對齊、struct_size 或 config 範圍 |
| -2 | `GVFG_PLAYBACK_ESTATE` | 檢查是否 start、模式是否啟用該路、單張操作是否在停止且已綁窗狀態 |
| -3 | `GVFG_PLAYBACK_EOUTPUT` | 檢查 WASAPI／GPU／視窗／記憶體及重啟流程；不能假設會自動恢復 |
| -4 | `GVFG_PLAYBACK_EQUEUE_FULL` | 保留值，目前 API 不回傳；queue 壓力由核心自動處理，單筆資料超出容量回傳 EINVAL |
| -5 | `GVFG_PLAYBACK_EDISCONTINUITY` | 協調 producer，重設時間軸；新音訊格式須以新 config stop/start |
| -6 | `GVFG_PLAYBACK_EAUDIO` | 影音模式的監聽音效已因輸出故障停用，影像繼續；提示一次，繼續獨立擷取／錄影。已啟用 audio reconnect 時繼續提交 PCM 等待恢復；否則重建 handle 才重試音效 |

影音模式的音訊輸出故障由音訊 submit 回傳 `EAUDIO`，
影像 submit 繼續。影音 start 遇到音效開啟失敗仍可成功，音訊 submit 會回報 `EAUDIO`。
未啟用 audio reconnect 時，停用狀態跨 stop/start/reset 保留，重建 handle 才重試音效。
start 前呼叫 `gvfg_playback_enable_audio_reconnect()` 後，影音模式約每秒重試一次 Windows 預設輸出裝置；
應用程式持續提交新的 PCM，輸出恢復後音訊 submit 會再回傳 OK。純音訊模式不重試，仍視為輸出失敗。
其他非同步輸出錯誤會由後續 submit 回報。start 成功不保證後續輸出一定正常。

### 5.5 控制 API 的細節

`gvfg_playback_set_sync_enabled(p, enabled)` 接受 0 或 1，其他值／NULL handle 回傳 EINVAL。
可在 start 前或運行中呼叫；0 立即使用獨立播放且不自動恢復同步，1 在條件穩定後恢復同步。
設定保留到 stop/start、reset_timeline；重新 create 的 handle 預設為 1。

| API | 狀態、ownership 與限制 |
|---|---|
| `default_config(config)` | NULL 時不操作；其餘填完整預設值與 struct_size |
| `create(out)` | out 不可 NULL；成功後 caller 擁有 handle，失敗時 out 為 NULL |
| `attach_window(p, hwnd)` | 綁定 HWND；NULL 隱藏輸出但保留模式與影像時間軸；不自動 start |
| `start(p, config)` | 必須為停止狀態；重設計數、queue、時鐘，沿用已設定音量與視窗 |
| `submit_video(p, frame)` | 已 start 且啟用影像；返回後無論成功與否，都必須結束 caller 自己的 Capture frame ownership |
| `submit_audio(p, pcm, bytes, ts)` | 已 start 且啟用音訊；成功返回前完成複製 |
| `present_image(p, image)` | 停止狀態且有 HWND，否則 ESTATE；同步等待工作完成，資料須有效到返回。影像未被 DXGI Present 接受（例如 GPU busy 或逾時）時回傳 EOUTPUT；OK 表示已 Present，不代表實體 scanout 完成 |
| `enable_audio_reconnect(p)` | 只能在 start 前呼叫，執行中回傳 ESTATE；只影響影音模式，設定隨 handle 保留 |
| `set_volume(p, gain)` | finite 0.0～2.0；可先設定再 start，0 是靜音而不是停音訊 |
| `reset_timeline(p)` | 取消舊待播資料並重設時間軸；保留 config，若原本在播放則恢復播放。須檢查回傳值 |
| `stop(p)` | 停止播放並取消待播資料；可重複呼叫 |
| `destroy(p)` | NULL 安全；停止播放並釋放 handle |
| `get_preview_info(p, info)` | 回傳影像資訊；尚未建立 Preview 時為零值 |
| `get_preview_stats(p, stats)` | 回傳呈現 FPS／計數；尚未建立 Preview 時為零值 |
| `set_signal_connected(p, connected)` | 僅接受 0／1，預設 1。0 顯示 helper 內建圖卡、1 隱藏。可在 attach 前設定，跨 stop/start/reset/reattach 保留；與 attach/destroy 在 HWND 執行緒序列化。圖卡隨視窗縮放，detach/destroy 釋放。此 API 不查詢 Capture、不更動影格或同步、不依 FPS 判斷訊號 |
| `strerror(status)` | 靜態字串，不可 free；未知值回傳 unknown error 文字 |

函式完整名稱皆為 `gvfg_playback_` 加上表中名稱。getters 的輸出指標不可 NULL。
控制操作含 present_image，須由 caller 序列化；一個影像與一個音訊 producer 可併行 submit。
Playback 不控制 Capture handle，亦不接管它的 read/release 或 channel lifecycle。
