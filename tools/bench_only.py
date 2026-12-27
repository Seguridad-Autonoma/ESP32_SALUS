"""This experimental build must never be selected for a robot upload."""
if 'COMMAND_LINE_TARGETS' not in globals():
    raise SystemExit("Bench prototype: no uploader configured")
if any('upload' in target or target == 'program' for target in COMMAND_LINE_TARGETS):
    raise SystemExit("Bench prototype: uploads disabled until remote recovery is verified")
