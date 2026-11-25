# EGO SD Card Multipart Upload Sample

This sample verifies background multipart uploads from an EGO device SD card. The SDK provides the device transport, multipart plan, submission, and query APIs. The cloud-side implementation is application-owned.

The sample uses Tencent Cloud COS as an example cloud service. `cos_multipart_helper.py` creates the COS multipart session, signs each part URL, completes the cloud-side multipart upload, and verifies the resulting object size. The SDK API does not depend on Tencent Cloud or any other specific cloud provider.

## Platform support

The C++ sample supports Windows and Linux builds. The Python automation and COS helper scripts support Windows, Linux, and macOS.

The minimum firmware version for SD card multipart upload is EGO or Wrist firmware `1.2.14`. The device must expose the multipart upload service through USB or Ethernet.

Windows produces `ob_ego_sdcard_multipart_upload.exe`. Linux produces `ob_ego_sdcard_multipart_upload` without a file extension.

## Files

- `ob_ego_sdcard_multipart_upload.exe` or `ob_ego_sdcard_multipart_upload` communicates with the device.
- `OrbbecSDK.dll` is the Windows SDK runtime library. Linux uses the corresponding SDK library.
- `extensions/` contains runtime SDK extensions and must remain available.
- `cos_multipart_helper.py` performs Tencent Cloud COS session creation, part signing, completion, and size verification.
- `run_sdcard_multipart_test.py` is the cross-platform automation entry point.
- `sdcard_multipart_test.json` contains the test configuration.
- `sdcard_multipart_test.example.json` is a generic configuration template.

## Prerequisites

Install Python 3.10 or newer and the Tencent Cloud COS Python SDK.

Windows:

```powershell
python -m pip install cos-python-sdk-v5
```

Linux or macOS:

```bash
python3 -m pip install cos-python-sdk-v5
```

The device must be connected, the firmware must be at least `1.2.14`, and the configured `sd_path` must exist on the device SD card. The COS credentials need permission to create multipart uploads, upload parts, complete uploads, abort uploads, and read the completed object size.

Do not commit real `secret_id` or `secret_key` values to the repository.

## Build

Enable the examples and the multipart upload sample when configuring CMake.

```bash
cmake -S . -B build -DOB_BUILD_EXAMPLES=ON -DOB_BUILD_EGO_SDCARD_MULTIPART_EXAMPLE=ON
cmake --build build --target ob_ego_sdcard_multipart_upload
```

The build does not require OpenCV, Poco, OpenSSL, or the Tencent Cloud C++ SDK. The post-build step copies the C++ executable, `cos_multipart_helper.py`, the automation script, and both JSON configuration files into the executable output directory.

## Configuration

Edit `sdcard_multipart_test.json`.

```json
{
  "device": "usb:AZEL764005B",
  "sd_path": "lixby01/part0001/EGO_AZEL764005B_20261106_103114_camera_right_part0001.mp4",
  "region": "ap-guangzhou",
  "bucket": "test-1326643791",
  "secret_id": "",
  "secret_key": "",
  "session_token": "",
  "ca_file": "",
  "object_key": "",
  "session": "",
  "exe": "",
  "timeout": 3600,
  "poll": 10
}
```

| Field | Required | Description |
| --- | --- | --- |
| `device` | Yes | Use `usb`, `usb:SERIAL`, or `net:DEVICE_IP`. |
| `sd_path` | Yes | Device SD card relative path. Use `/` as the separator. |
| `region` | Yes | Tencent Cloud COS region, such as `ap-guangzhou`. |
| `bucket` | Yes | Complete COS bucket name, usually including the APPID suffix. |
| `secret_id` | Yes | Tencent Cloud SecretId. Leave empty to enter it at runtime. |
| `secret_key` | Yes | Tencent Cloud SecretKey. Leave empty to enter it at runtime. |
| `session_token` | No | Temporary credential token. Leave empty for permanent credentials. |
| `ca_file` | No | Custom PEM CA bundle path. Usually empty. |
| `object_key` | No | COS object key. The script generates one when empty. |
| `session` | No | Local session file path. The script generates one when empty. |
| `exe` | No | Sample executable path. The script searches common build output directories when empty. |
| `timeout` | No | Maximum test wait time in seconds. The default is `3600`. |
| `poll` | No | Device query interval in seconds. The default is `10`. |

The credentials can also be supplied through environment variables.

```powershell
$env:TENCENT_COS_SECRET_ID = "your-secret-id"
$env:TENCENT_COS_SECRET_KEY = "your-secret-key"
$env:TENCENT_COS_SESSION_TOKEN = "your-session-token"
$env:TENCENT_COS_CA_FILE = "C:/certs/ca-bundle.pem"
$env:ORBBEC_COS_PYTHON = "C:/Python311/python.exe"
```

`TENCENT_COS_SESSION_TOKEN` is used with temporary Tencent Cloud credentials. `TENCENT_COS_CA_FILE` selects a custom PEM certificate bundle. `ORBBEC_COS_PYTHON` selects the Python interpreter used to run `cos_multipart_helper.py`. These environment variables are optional when the corresponding values are already present in the JSON configuration or when the default Python interpreter and certificate store are suitable.

## Run the automated test

Run the script from the directory containing the executable, SDK runtime files, helper script, and configuration file.

Windows:

```powershell
python .\run_sdcard_multipart_test.py --config .\sdcard_multipart_test.json
```

Linux or macOS:

```bash
python3 ./run_sdcard_multipart_test.py --config ./sdcard_multipart_test.json
```

The same script supports Ethernet by changing `device` to a value such as `net:192.168.1.100`.

## Test sequence

The automation script performs the following sequence.

1. It starts `ob_ego_sdcard_multipart_upload submit` and sends the complete signed part plan to the device.
2. The submit process exits while the device continues uploading parts in the background.
3. The script starts a new `query` process every `poll` seconds and reads the current device state.
4. After all parts are uploaded, it starts `complete` and asks Tencent Cloud COS to complete the object.
5. It reads the completed COS object size and compares it with the file size reported by the device.

Repeated `query` processes are expected. They do not submit the upload again. A successful run ends with the COS object size verification message.

## Failure handling

- The generated `.session` file is retained after a submission error or timeout so the task can be queried later.
- Increasing progress means that the device task is still running.
- A stalled task or a `failed` or `cancelled` phase requires checking the device connection, SD card path, COS permissions, and network connection.
- Each new submission should use a new session file and a new COS object key.

## Run the C++ sample manually

The C++ sample can also be run without the automation script.

```text
ob_ego_sdcard_multipart_upload.exe submit usb:SERIAL SESSION_FILE SD_CARD_PATH COS_OBJECT_KEY
ob_ego_sdcard_multipart_upload.exe query usb:SERIAL SESSION_FILE
ob_ego_sdcard_multipart_upload.exe complete usb:SERIAL SESSION_FILE
```

Manual execution still requires `cos_multipart_helper.py` and the Tencent Cloud COS Python SDK for URL signing and final completion. A different cloud provider can be used by replacing this helper with an equivalent application-side cloud adapter.
