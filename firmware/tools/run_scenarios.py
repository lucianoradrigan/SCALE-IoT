"""Run the documented fixed P0 profile and preserve CSV summaries."""
from pathlib import Path
import json
import subprocess
root=Path(__file__).resolve().parents[1]
profile=json.loads((root/'scenarios/p0.json').read_text())
assert profile['seed']==42 and profile['virtual_duration_us']==6000000
subprocess.run(['make','platforms/host/scenario'],cwd=root,check=True)
for run in profile['runs']:
    output=root/'results'/(run['name']+'.csv')
    with output.open('w') as stream:
        subprocess.run([str(root/'platforms/host/scenario'),str(run['node_count']),str(run['loss_per_mille'])],
                       cwd=root,stdout=stream,check=True)
    print(output)
