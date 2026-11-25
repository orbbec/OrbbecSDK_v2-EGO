# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.

import argparse
import logging
import os
from pathlib import Path
import sys
import uuid


SESSION_VERSION = "ego-sdcard-multipart-v1"
MAX_PARTS = 10000
URL_LIFETIME = 3600


class SampleError(Exception):
    pass


def required_env(name):
    value = os.environ.get(name)
    if not value:
        raise SampleError(f"Set environment variable {name}")
    return value


def cos_client(region):
    from qcloud_cos import CosConfig, CosS3Client

    ca_file = os.environ.get("TENCENT_COS_CA_FILE")
    if ca_file:
        os.environ["REQUESTS_CA_BUNDLE"] = ca_file
    config = CosConfig(
        Region=region,
        SecretId=required_env("TENCENT_COS_SECRET_ID"),
        SecretKey=required_env("TENCENT_COS_SECRET_KEY"),
        Token=os.environ.get("TENCENT_COS_SESSION_TOKEN"),
        Scheme="https",
    )
    # A timed-out COS mutation may already have taken effect.
    return CosS3Client(config, retry=0)


def lines_from(path, *, session=False):
    try:
        contents = path.read_text(encoding="utf-8")
    except UnicodeDecodeError:
        # The previous Windows sample saved object keys in the ANSI code page.
        if not session or os.name != "nt":
            raise
        contents = path.read_text(encoding="mbcs")
    lines = contents.removesuffix("\n").split("\n")
    if any(not line or "\0" in line for line in lines):
        raise SampleError(f"Incomplete or invalid {'session' if session else 'COS exchange'} file")
    return lines


def lines_text(lines):
    if any(not line or any(character in line for character in "\r\n\0") for line in lines):
        raise SampleError("COS exchange and session fields must be nonempty single lines")
    return "\n".join(lines) + "\n"


def part_count(value):
    if len(value) > 5 or not value.isascii() or not value.isdecimal() or not 1 <= int(value) <= MAX_PARTS:
        raise SampleError("Invalid COS part count")
    return int(value)


def cloud_session(path):
    lines = lines_from(path, session=True)
    if len(lines) != 8 or lines[0] != SESSION_VERSION:
        raise SampleError("Unrecognized session file format")
    _, _, _, region, bucket, key, upload_id, count = lines
    return cos_client(region), {"Bucket": bucket, "Key": key, "UploadId": upload_id}, part_count(count)


def prepare(session, exchange):
    request = lines_from(exchange)
    if len(request) != 3:
        raise SampleError("Invalid COS prepare request")
    serial, key, count_text = request
    count = part_count(count_text)
    order_id = str(uuid.uuid4())
    region = required_env("TENCENT_COS_REGION")
    bucket = required_env("TENCENT_COS_BUCKET")
    session_fields = [SESSION_VERSION, serial, order_id, region, bucket, key]
    lines_text(session_fields)
    client = cos_client(region)
    target = {"Bucket": bucket, "Key": key}

    try:
        output = session.open("x", encoding="utf-8", newline="\n")
    except FileExistsError:
        raise SampleError("Use a new session file for each upload") from None
    upload_id = None
    try:
        with output:
            reply = client.create_multipart_upload(**target)
            upload_id = reply.get("UploadId")
            if not upload_id:
                raise SampleError("COS initialization returned no UploadId")
            output.write(lines_text([*session_fields, upload_id, count_text]))
            output.flush()
            os.fsync(output.fileno())
        urls = [
            client.get_presigned_url(
                **target,
                Method="PUT",
                Expired=URL_LIFETIME,
                Params={"partNumber": str(number), "uploadId": upload_id},
            )
            for number in range(1, count + 1)
        ]
        if any(not url.startswith("https://") for url in urls):
            raise SampleError("COS signing returned a URL without HTTPS")
        exchange.write_text(lines_text(urls), encoding="utf-8", newline="\n")
    except BaseException:
        if upload_id:
            try:
                client.abort_multipart_upload(**target, UploadId=upload_id)
            except Exception:
                print(f"COS cleanup before device submission failed. Check UploadId {upload_id}.", file=sys.stderr)
                raise
        session.unlink()
        raise


def complete(session, exchange):
    size, *etags = lines_from(exchange)
    if len(size) > 20 or not size.isascii() or not size.isdecimal() or int(size) == 0:
        raise SampleError("Invalid file size reported by the device")
    expected_size = int(size)
    client, target, count = cloud_session(session)
    if len(etags) != count:
        raise SampleError("ETag count does not match the upload session")
    parts = [{"PartNumber": number, "ETag": etag} for number, etag in enumerate(etags, 1)]
    client.complete_multipart_upload(**target, MultipartUpload={"Part": parts})
    try:
        metadata = client.head_object(Bucket=target["Bucket"], Key=target["Key"])
        actual_size = int(metadata["Content-Length"])
    except (Exception, KeyboardInterrupt):
        print("COS accepted the merge. Check the object size in COS before retrying.", file=sys.stderr)
        raise
    if actual_size != expected_size:
        raise SampleError(f"COS accepted the merge, but the object size is {actual_size}, expected {expected_size} bytes")


def main():
    parser = argparse.ArgumentParser(description="COS operations for the EGO multipart upload sample")
    parser.add_argument("operation", choices=("prepare", "complete", "abort"))
    parser.add_argument("session", type=Path)
    parser.add_argument("exchange", type=Path, nargs="?")
    args = parser.parse_args()
    if (args.operation == "abort") != (args.exchange is None):
        parser.error("prepare and complete require an exchange file")

    # The underlying SDK can include request URLs and auth headers in its logs.
    logging.disable(logging.CRITICAL)
    try:
        from qcloud_cos.cos_exception import CosClientError, CosServiceError
    except ImportError:
        print("Install the Tencent COS SDK with python -m pip install cos-python-sdk-v5", file=sys.stderr)
        return 1
    try:
        if args.operation == "prepare":
            prepare(args.session, args.exchange)
        elif args.operation == "complete":
            complete(args.session, args.exchange)
        else:
            client, target, _ = cloud_session(args.session)
            client.abort_multipart_upload(**target)
    except CosServiceError as error:
        print(f"COS {args.operation} failed (HTTP {error.get_status_code()}, COS code {error.get_error_code()})", file=sys.stderr)
        return 1
    except CosClientError:
        print(f"COS {args.operation} request failed. Check credentials, connectivity and COS state before retrying.", file=sys.stderr)
        return 1
    except (SampleError, OSError) as error:
        print(error, file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("COS operation interrupted. Check COS state before retrying.", file=sys.stderr)
        return 1
    except Exception as error:
        print(f"COS {args.operation} failed ({type(error).__name__})", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
