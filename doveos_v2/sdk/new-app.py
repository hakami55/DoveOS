"""Create a GTK2 app scaffold without overwriting existing files."""
from pathlib import Path
import argparse, re, json

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('app_id')
    parser.add_argument('destination',type=Path)
    parser.add_argument('--name')
    args=parser.parse_args()
    if not re.fullmatch(r'[a-z][a-z0-9-]{0,47}',args.app_id):
        parser.error('app_id must start with a lowercase letter and use a-z, 0-9 or - (max 48 characters)')
    name=args.name or args.app_id.replace('-',' ').title()
    if any(ord(c)<32 for c in name): parser.error('name cannot contain control characters')
    target=args.destination.resolve()
    if target.exists(): parser.error('destination already exists; choose a new directory')
    sdk=Path(__file__).resolve().parent
    # Record the SDK version the project was created with, from doveos.h itself.
    found=re.search(r'^#define DOVEOS_SDK_VERSION "([^"]+)"',(sdk/'doveos.h').read_text(encoding='utf-8'),re.M)
    if not found: parser.error('could not read DOVEOS_SDK_VERSION from doveos.h')
    sdk_version=found.group(1)
    # UTF-8 source supports names outside the BMP without invalid C surrogates.
    c_name=json.dumps(name,ensure_ascii=False)[1:-1]
    source=(sdk/'templates/application.c').read_text().replace('@APP_ID@',args.app_id).replace('@APP_NAME@',c_name)
    target.mkdir(parents=True)
    (target/'main.c').write_text(source,encoding='utf-8')
    (target/'app.json').write_text(json.dumps({'id':args.app_id,'name':name,'sdk':sdk_version},indent=2)+'\n',encoding='utf-8')
    (target/'README.txt').write_text('Build with SDK/build-app.sh main.c '+args.app_id+'\nPackage with SDK/package-app.py app.json '+args.app_id+' release-directory\n',encoding='utf-8')
    print(target)
if __name__=='__main__': main()
