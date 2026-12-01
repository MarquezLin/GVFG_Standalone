# GVFG 擷取與播放錯誤處理

依目前公開標頭、gvfg_error_state.h、Capture facade 與 vendor adapter 整理。
Capture 與 Playback 是兩套 status，必須使用各自的 strerror，不可只看相同整數就混用。

## 1. Capture status

| 值 | 名稱 | 意義 |
|---:|---|---|
| 0 | GVFG_OK | 操作成功 |
| -1 | GVFG_EINVAL | 參數或 token 不符 |
| -2 | GVFG_ENODEV | 沒有裝置或無法開啟 |
| -3 | GVFG_ESTATE | channel／read／held token 狀態不允許操作 |
| -4 | GVFG_EIO | SDK／backend I/O、GPU 或內部 extension 失敗 |
| -5 | GVFG_ENOTSUP | 不支援的格式或功能 |
| -6 | GVFG_ETIMEOUT | 等待期限用完或 start 未取得有效 signal |
| -7 | GVFG_EBUSY | 裝置或資源忙碌 |

目前 GigabyteCaptureSession::from_vendor 將 OK 轉 GVFG_OK、DEV_BUSY 轉 EBUSY、
CONTEXT_ERROR 轉 ESTATE、VIDEO_CHN_INVALID 轉 EINVAL，其餘 vendor 失敗轉 EIO。
不要沿用曾經存在的 vendor 正數原樣回傳說明。

## 2. 詳細文字與內部 detail

ChannelErrorState 由 handle 逐 channel 持有，facade／adapter 使用同一份錯誤狀態，
mutex 保護 message 與 vendor detail。公開 detail 是客戶可理解的操作原因；
內部 vendor_detail 另保存 API、原始 code 與名稱，供 private debug API 使用。

公開程式可在 Capture 失敗時查 `gvfg_get_channel_last_sdk_error_detail()`，
搭配原始 API 名稱與 status。SDK 沒有宣告呼叫端 GetLastError() 就等於本次 SDK 錯誤；
不要在 DLL 返回後任意讀 Win32 last-error 作為 SDK 的權威原因。
正常 timeout／stop wake 不應當成永久故障，舊 detail 也不能自動配到下一次 timeout。

```cpp
gvfg_frame_t frame{};
const auto st = gvfg_read_channel_frame(handle, channel, &frame, 100);
if (st == GVFG_OK) {
    // 在這裡完成使用、複製或 submit Playback。
    const auto released = gvfg_release_channel_frame(handle, channel, &frame);
    // released 也需要檢查；不要先修改原 token。
} else if (st != GVFG_ETIMEOUT) {
    char detail[512]{};
    gvfg_get_channel_last_sdk_error_detail(handle, channel, detail, sizeof(detail));
    // 顯示 API 名稱、gvfg_strerror(st) 與公開 detail。
}
```

## 3. Playback status 與非同步錯誤

Playback 的錯誤型別是 gvfg_playback_status_t：OK=0、EINVAL=-1、ESTATE=-2、
EOUTPUT=-3、EQUEUE_FULL=-4（保留值，目前 API 不回傳）、EDISCONTINUITY=-5、EAUDIO=-6。
例如 Capture 的 -4 是 EIO，Playback 的 -4 則是保留的 EQUEUE_FULL；兩套狀態碼不能混用 strerror。

submit 是接受／複製，不是實體輸出完成。其他非同步輸出失敗會由後續 submit 回報；
start 或 submit 成功不保證後續輸出一定正常。
影音模式遇到音訊輸出故障時，停用該 handle 的監聽音效，影像繼續播放；後續音訊 submit 回傳 EAUDIO。影音 start 也可能在音效開啟失敗時成功，應檢查後續音訊 submit。預設此停用狀態跨 stop/start/reset 保留，需先協調 producer，再銷毀並重建 Playback handle 才會重試音效；若 start 前呼叫過 `gvfg_playback_enable_audio_reconnect()`，影音模式會約每秒重試預設輸出，恢復後音訊 submit 再回傳 OK。獨立擷取與錄音可繼續。純音訊模式的輸出故障回報 EOUTPUT。

| 情況 | ownership 與後續處理 |
|---|---|
| read timeout／失敗，沒有 frame | 不 release 未取得的 token |
| read 成功，submit 成功 | submit 完成複製，release 原始 token |
| read 成功，submit 拒收／失敗 | 仍 release 原始 token；若要重試，先保存應用程式自有副本 |
| Playback queue 壓力 | 自動進入獨立播放並略過過時資料；不因 queue 滿而停止擷取，單筆超出配置容量則是 EINVAL |
| Playback timestamp 不連續 | 協調 producer 後 reset；音訊格式改變用新 config stop/start |
| 過期預覽或 GPU busy 略過 | 不當成 Capture failure；公開 skipped_presents 僅涵蓋預覽端略過數，不包含同步核心提前捨棄的所有影格 |
| Playback EAUDIO | 提示一次監聽音效停用；繼續影像與獨立擷取／錄音。已啟用 audio reconnect 時持續提交 PCM 等待恢復，否則需重建 Playback handle 才重試音效 |
| Playback present_image EOUTPUT | 單張影像未被 Present 接受（例如 GPU busy 或逾時）；可稍後重試 |
| Playback EOUTPUT | 檢查裝置／視窗與輸出路徑，明確決定重啟，不無限重試 |

## 4. 生命週期與 Demo

關閉前先停止並 join producer，完成所有成功 read 的 release，再結束 Playback 與 Capture。
不要讓另一個 thread 在 handle destroy 後繼續呼叫 getter／submit。
reset/stop 是取消待播資料，不是錯誤重試或無損 drain。

Customer Demo 只顯示 API 名稱與必要公開錯誤；queue／PTS／driver counters 屬於另行選用的診斷。
內部分支的 Debug diagnostics 與 Release Demo 分開，不能把內部輸出當成公開 API 契約。
完整欄位與狀態限制見 [API Reference](GVFG_Customer_doc/GVFG_CUSTOMER_API_REFERENCE.zh-TW.md)，
操作流程見 [Playback 手冊](GVFG_PLAYBACK_API.zh-TW.md)。
