"""Versioned gateway policy encoding; no sensor/model work is done here."""
import argparse
import sys
from pathlib import Path
import mcu_policy_pb2 as pb


def build_config(identity, version, telemetry='both', operation='continuous',
                 sleep_s=0, cycles=0, max_awake_ms=0, odr=1600, gyro=500,
                 send_interval_s=0, model_version=1, inference_every_windows=1,
                 inference_interval_ms=0, publish_features=False, communication='live',
                 upload_interval_ms=60000, upload_window_ms=10000,
                 upload_max_records=0, upload_threshold_records=0):
    modes = {'raw': pb.RAW, 'inference': pb.INFERENCE, 'both': pb.BOTH}
    runs = {'continuous': pb.CONTINUOUS, 'duty': pb.DUTY_CYCLED}
    if telemetry not in modes or operation not in runs:
        raise ValueError('Invalid telemetry or operation')
    if not identity or len(identity) > 63 or any(ord(c) < 33 or ord(c) > 126 or c in '/+#' for c in identity):
        raise ValueError('Invalid identity')
    if not 1 <= version <= 2147483647:
        raise ValueError('A positive configuration version is required')
    if odr not in (25, 50, 100, 200, 400, 800, 1600) or gyro not in (125, 250, 500, 1000, 2000):
        raise ValueError('Unsupported sampling frequency or gyro range')
    if not 0 <= send_interval_s <= 3600 or not 0 <= inference_every_windows <= 1000000 or not 0 <= inference_interval_ms <= 3600000:
        raise ValueError('Publication or inference cadence exceeds MCU limits')
    if operation == 'duty' and not (1 <= sleep_s <= 86400 and 1 <= cycles <= 1000000 and 1 <= max_awake_ms <= 86400000):
        raise ValueError('Duty mode requires sleep_s, cycles and max_awake_ms')
    if operation == 'continuous':
        sleep_s = cycles = max_awake_ms = 0
    if telemetry != 'raw' and not 1 <= model_version <= 2147483647:
        raise ValueError('Inference requires a resident model version')
    communications = {'live': pb.LIVE, 'sd-only': pb.SD_ONLY, 'store-forward': pb.STORE_FORWARD}
    if communication not in communications or (communication != 'live' and operation != 'continuous'):
        raise ValueError('Buffered communication requires continuous capture')
    if not 0 <= upload_max_records <= 4294967295 or not 0 <= upload_threshold_records <= 4294967295:
        raise ValueError('Invalid upload record limits')
    if communication == 'store-forward' and not (1 <= upload_interval_ms <= 86400000 and 1 <= upload_window_ms <= 3600000):
        raise ValueError('Invalid upload interval/window')
    config = pb.Config(id_device=identity, config_version=version,
                       acc_sampling=odr, gyro_sensibility=gyro,
                       send_interval_s=send_interval_s,
                       model_version=model_version if telemetry != 'raw' else 0,
                       infer_source=2 if telemetry != 'raw' else 0)
    config.mcu_policy.CopyFrom(pb.McuPolicy(version=1 if communication=='live' else 2, telemetry=modes[telemetry],
        operation=runs[operation], sleep_time_s=sleep_s, cycles_per_wake=cycles,
        max_awake_ms=max_awake_ms, inference_every_windows=inference_every_windows,
        inference_interval_ms=inference_interval_ms, publish_features=publish_features,
        communication=communications[communication],
        upload_interval_ms=upload_interval_ms if communication!='live' else 0,
        upload_window_ms=upload_window_ms if communication!='live' else 0,
        upload_max_records=upload_max_records if communication!='live' else 0,
        upload_threshold_records=upload_threshold_records if communication!='live' else 0))
    return config


def decode_ack(payload, identity, requested_version, expected_policy=None):
    ack = pb.ConfigAck.FromString(payload)
    if ack.id_device != identity or ack.config_version != requested_version:
        raise ValueError('Unrelated configuration acknowledgement')
    required = expected_policy.version if expected_policy is not None else 1
    if ack.policy_supported_version < required:
        raise ValueError('Device did not acknowledge policy extension support')
    if not ack.applied or ack.config_version_active != requested_version:
        raise ValueError('Configuration rejected; inspect the returned active policy')
    if expected_policy is not None and ack.mcu_policy_active != expected_policy:
        raise ValueError('Acknowledged policy differs from requested policy')
    return ack


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--id', required=True, dest='identity')
    parser.add_argument('--version', type=int, required=True)
    parser.add_argument('--telemetry', choices=['raw', 'inference', 'both'], default='both')
    parser.add_argument('--operation', choices=['continuous', 'duty'], default='continuous')
    parser.add_argument('--sleep-s', type=int, default=0)
    parser.add_argument('--cycles', type=int, default=0)
    parser.add_argument('--max-awake-ms', type=int, default=0)
    parser.add_argument('--odr', type=int, default=1600)
    parser.add_argument('--gyro', type=int, default=500)
    parser.add_argument('--send-interval-s', type=int, default=0)
    parser.add_argument('--model-version', type=int, default=1)
    parser.add_argument('--inference-every-windows', type=int, default=1)
    parser.add_argument('--inference-interval-ms', type=int, default=0)
    parser.add_argument('--publish-features', action='store_true')
    parser.add_argument('--communication', choices=['live','sd-only','store-forward'], default='live')
    parser.add_argument('--upload-interval-ms', type=int, default=60000)
    parser.add_argument('--upload-window-ms', type=int, default=10000)
    parser.add_argument('--upload-max-records', type=int, default=0)
    parser.add_argument('--upload-threshold-records', type=int, default=0)
    parser.add_argument('--output', type=Path, required=True)
    args = vars(parser.parse_args()); output = args.pop('output')
    try:
        config = build_config(**args)
    except ValueError as error:
        parser.error(str(error))
    output.write_bytes(config.SerializeToString())
    print(f'/topic/nebulaedge/{config.id_device}/config', file=sys.stderr)


if __name__ == '__main__':
    main()
