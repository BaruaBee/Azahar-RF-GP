"""Compile the production transaction, then interrupt it at each rename in a separate process."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

src = Path(__file__).resolve().parents[3] / "src/core/hle/service/am/install_transaction.h"
work = Path(tempfile.mkdtemp(prefix="rf-install-test-", dir=Path.cwd()))
shutil.copyfile(src, work / "install_transaction.h")
(work / "common").mkdir()
(work / "common/file_util.h").write_text(r'''
#pragma once
#include <fstream>
#include <filesystem>
#include <cstdlib>
namespace FileUtil {
int seq=0, crash=0, fail=0, again=0;
bool bad_sync=false, bad_delete=false;
struct IOFile {
    IOFile(const std::string& name,const char*):in(name){}
    std::ifstream in;
    bool IsOpen(){return !!in;}
    bool Sync(){return !bad_sync;}
    bool Close(){in.close();return !!in;}
};
bool SyncDirectory(const std::string&){return true;}
bool Delete(const std::string& p){return !bad_delete && std::filesystem::remove(p);}
bool Rename(const std::string& src,const std::string& dst){
    ++seq;
    if (fail==seq || again==seq) return false;
    std::error_code error;
    std::filesystem::rename(src,dst,error);
    if(!error && crash==seq) std::_Exit(61);
    return !error;
}
}
''')
(work / "main.cpp").write_text(r'''
#include "install_transaction.h"
#include <cassert>
using Tx=Service::AM::InstallTransaction;
int main(int argc,char** argv){
    assert(argc==5);
    FileUtil::crash=std::atoi(argv[1]); FileUtil::fail=std::atoi(argv[2]);
    FileUtil::again=std::atoi(argv[3]); const std::string mode=argv[4];
    const std::string journal="private/cia";
    if(mode=="recover")return Tx::Recover(journal)?0:52;
    if(mode=="scope" || mode=="unknown"){
        auto id=Tx::PendingTitle(journal);
        assert(id==(mode=="scope"?0x0004000000010000ULL:0ULL));
        assert(!Tx::UnrelatedGame(id,0x0004000000010000ULL));
        assert(!Tx::UnrelatedGame(id,0x0004001000020000ULL));
        assert(!Tx::UnrelatedGame(id,0));
        assert(Tx::UnrelatedGame(id,0x0004000000020000ULL)==(mode=="scope"));
        assert(!Tx::UnrelatedGame(0x0004008c00010000ULL,0x0004000000010000ULL));
        assert(!Tx::UnrelatedGame(0x0004000e00010000ULL,0x0004000000010000ULL));
        return 0;
    }
    Tx batch;
    assert(!batch.Plan("sdmc/title/00040000/00010000/data/00000001/save.app"));
    assert(!batch.Plan("sdmc/title/00040000/00010000/content/../../data/00000001.app"));
    std::vector<std::string> files={"dbs/ticket.db/0004000000010000.0000000000000010.tik",
        "sdmc/title/00040000/00010000/content/00000001.app","sdmc/title/00040000/00010000/content/00000002.app","sdmc/title/00040000/00010000/content/00000000.tmd"};
    if(mode=="mixed")files.insert(files.begin()+1,"sdmc/title/00040000/00010000/content/00000003.app");
    for(const auto& p:files) if(!batch.Plan(p))return 32;
    assert(batch.Plan("sdmc/title/00040000/00010000/content/11111111.app",true));
    if(!batch.Begin(journal,"abcdef-123:42"))return 52;
    for(const auto& p:files){
        auto staged=batch.Stage(p); assert(!staged.empty());
        std::ofstream out(staged); out<<"new"; out.close(); assert(out.good());
        if(mode=="partial")std::_Exit(61);
    }
    if(mode=="cancel")return 0;
    if(mode=="staging")std::_Exit(61);
    if(mode=="sync")FileUtil::bad_sync=true;
    if(mode=="cleanup")FileUtil::bad_delete=true;
    if(!batch.Commit([&]{return mode!="cutoff";}))return 31;
    if(mode=="committed")std::_Exit(61);
    return 0;
}
''')
if os.name == "nt":
    subprocess.run(["cl.exe","/nologo","/EHsc","/std:c++20","/O2","main.cpp"], cwd=work, check=True)
else:
    subprocess.run(["c++","-std=c++20","-O2","main.cpp","-o","main.exe"], cwd=work, check=True)

original = ["dbs/ticket.db/0004000000010000.0000000000000010.tik",
            "sdmc/title/00040000/00010000/content/00000001.app","sdmc/title/00040000/00010000/content/00000002.app","sdmc/title/00040000/00010000/content/00000000.tmd"]
obsolete = "sdmc/title/00040000/00010000/content/11111111.app"
saves = ["sdmc/title/00040000/00010000/data/00000001/game.sav","extdata/preferences.dat"]
cases = []
def run(name, mode="normal", crash=0, fail=0, again=0, expected=0, committed=False):
    folder = work/name
    (folder/"private").mkdir(parents=True)
    for f in original+[obsolete]+saves:
        p = folder/f
        p.parent.mkdir(parents=True,exist_ok=True)
        p.write_bytes(b"old")
    def snap():
        return {p.relative_to(folder).as_posix():p.read_bytes() for p in folder.rglob('*') if p.is_file()}
    def execute(kind,rc=0,k=0,f=0,a=0):
        res=subprocess.run([work/"main.exe",str(k),str(f),str(a),kind],cwd=folder)
        assert rc==res.returncode,(name,kind,rc,res.returncode)
        assert all((folder/p).read_bytes()==b"old" for p in saves)
    old=snap()
    if name=="orphan":
        backup=folder/(original[1]+".rfbackup")
        backup.write_bytes(b"precious")
        execute("normal",32)
        assert backup.read_bytes()==b"precious"
    else:
        execute(mode,expected,crash,fail,again)
        if name in ("missing-swap","missing-done"):
            # Hide only this fixture's content. Recovery must keep the journal,
            # preserve saves and confine the restriction to this title family.
            content=folder/"sdmc/title/00040000/00010000/content"
            content.rename(folder/"hidden")
            execute("recover",52)
            execute("scope")
            execute("recover",52)
            execute("scope")
            (folder/"hidden").rename(content)
        if name=="torn":
            journal=folder/"private/cia.swap"
            journal.write_bytes(journal.read_bytes()[:-2])
            execute("unknown")
            incomplete=snap()
            execute("recover",52)
            assert snap()==incomplete
        else:
            if name=="recovery-interrupt": execute("recover",61,1)
            if name=="recovery-fail": execute("recover",52,0,1)
            execute("recover")
            execute("recover")
            after=snap()
            if committed:
                expected_files={p:b"new" for p in original}
                expected_files["private/cia.receipt"]=b"abcdef-123:42"
                expected_files.update({p:b"old" for p in saves})
                assert after==expected_files,after
            else: assert after==old,(name,after)
            execute("cancel")
            assert snap()==after
    cases.append(name)
    print("PASS",name)

run("success",committed=True)
run("cancel","cancel")
run("cancel-at-cutoff","cutoff",expected=31)
run("sync-error","sync",expected=31)
for n in range(1,9): run("fail-"+str(n),fail=n,expected=31)
for n in range(1,9): run("exit-"+str(n),crash=n,expected=61)
for n in range(1,10): run("mixed-"+str(n),"mixed",crash=n,expected=61)
run("partial","partial",expected=61)
run("staging","staging",expected=61)
run("exit-after-commit","committed",expected=61,committed=True)
run("cleanup-error","cleanup",committed=True)
run("rollback-error",fail=6,again=7,expected=31)
run("recovery-interrupt",crash=6,expected=61)
run("recovery-fail",crash=6,expected=61)
run("missing-swap",crash=5,expected=61)
run("missing-done","committed",expected=61,committed=True)
run("torn",crash=3,expected=61)
run("orphan")
print(len(cases),"passed; saves and extdata unchanged",hashlib.sha256(src.read_bytes()).hexdigest())
