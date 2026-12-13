"""Compile the production transaction, then interrupt it at each rename in a separate process."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[3] / "src/core/hle/service/am/install_transaction.h"
work = Path(tempfile.mkdtemp(prefix="rf-install-test-", dir=Path.cwd()))
# Inject one failure at the decision-directory barrier, including on Windows.
header = src.read_text(encoding="utf8")
hook = "static bool SyncJournal(const std::string& path) {"
assert header.count(hook) == 1
(work / "install_transaction.h").write_text(header.replace(hook, hook +
    ' if (FileUtil::fail_done && path.ends_with(".done")) return false;'), encoding="utf8")
(work / "common").mkdir()
(work / "common/file_util.h").write_text(r'''
#pragma once
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <cstdlib>
namespace FileUtil {
int seq=0, crash=0, fail=0, again=0, file_syncs=0, dir_syncs=0, fail_dir_at=0;
bool fail_done=false, bad_sync=false, bad_delete=false, bad_open=false, bad_close=false, bad_dir=false;
struct IOFile {
    IOFile(const std::string& name,const char* mode)
        : file(bad_open ? nullptr : std::fopen(name.c_str(),mode)),
          writable(std::string(mode).find_first_of("+wa") != std::string::npos) {}
    std::FILE* file;
    bool writable;
    ~IOFile(){if(file)std::fclose(file);}
    bool IsOpen(){return file!=nullptr;}
    // Bionic fflush rejects a read-only stream. Desktop libc may silently accept it.
    bool Sync(){++file_syncs;return writable && !bad_sync && std::fflush(file)==0;}
    bool Close(){int rc=std::fclose(file);file=nullptr;return rc==0 && !bad_close;}
};
bool SyncDirectory(const std::string&){
    bool ok=!bad_dir;bad_dir=false;
    return ++dir_syncs!=fail_dir_at && ok;
}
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
    assert(batch.ReplacesFiles() == (mode != "first"));
    if(!batch.Begin(journal,"abcdef-123:42",mode.starts_with("plus")))return 52;
    for(const auto& p:files){
        auto staged=batch.Stage(p); assert(!staged.empty());
        std::ofstream out(staged); out<<"new"; out.close(); assert(out.good());
        if(mode=="partial")std::_Exit(61);
    }
    if(mode=="cancel" || mode=="plus-cancel")return 0;
    if(mode=="staging")std::_Exit(61);
    if(mode=="sync")FileUtil::bad_sync=true;
    if(mode=="open")FileUtil::bad_open=true;
    if(mode=="close")FileUtil::bad_close=true;
    if(mode=="dir")FileUtil::bad_dir=true;
    if(mode=="cleanup")FileUtil::bad_delete=true;
    if(mode.starts_with("plus-dir-"))FileUtil::fail_dir_at=std::stoi(mode.substr(9));
    int polls=0;
    bool entered=false;
    const auto enter=[&]{
        assert(FileUtil::file_syncs==files.size() && FileUtil::dir_syncs==2);
        entered=true;
        if(mode=="plus-late-original")std::ofstream(files[1]+".gp-abcdef-123-42.bak")<<"keep";
        if(mode=="plus-late-backup")std::ofstream(files[1]+".rfbackup")<<"keep";
        if(mode=="plus-vanished")std::filesystem::remove(files[1]+".rfpart");
        if(mode=="plus-uncertain")FileUtil::fail_done=true;
        return mode!="cutoff" && mode!="plus-cutoff";
    };
    const auto keep_running=[&]{
        assert(!entered && !FileUtil::seq);
        return !mode.starts_with("plus-stop-") || ++polls!=std::stoi(mode.substr(10));
    };
    if(!batch.Commit(enter, keep_running)){
        const std::string reason=batch.CommitError()?batch.CommitError():"";
        if(mode.starts_with("plus-late-"))assert(reason=="conflict" && !FileUtil::seq);
        if(mode=="plus-vanished")assert(reason=="stage_missing" && !FileUtil::seq);
        if(mode=="plus-uncertain")assert(reason=="recovery" && FileUtil::seq==8);
        if(mode=="sync")assert(reason=="stage_sync");
        if(mode=="open")assert(reason=="stage_open");
        if(mode=="close")assert(reason=="stage_close");
        if(mode=="dir" || mode.starts_with("plus-dir-"))assert(reason=="dir_sync");
        if(mode.starts_with("plus-stop-"))assert(!entered && reason.empty() && !FileUtil::seq);
        if(mode=="cutoff" || mode=="plus-cutoff")assert(reason.empty());
        if(FileUtil::fail)assert(reason=="backup_failed" || reason=="publish_failed");
        return 31;
    }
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
    for f in original:
        (folder/f).parent.mkdir(parents=True,exist_ok=True)
    for f in (saves if mode=="first" else original+[obsolete]+saves):
        p = folder/f
        p.parent.mkdir(parents=True,exist_ok=True)
        p.write_bytes(b"old")
    def snap():
        return {p.relative_to(folder).as_posix():p.read_bytes() for p in folder.rglob('*') if p.is_file()}
    def execute(kind,rc=0,k=0,f=0,a=0):
        res=subprocess.run([work/"main.exe",str(k),str(f),str(a),kind],cwd=folder)
        assert rc==res.returncode,(name,kind,rc,res.returncode)
        assert all((folder/p).read_bytes()==b"old" for p in saves)
    suffix=".gp-abcdef-123-42.bak"
    if mode=="plus-conflict":
        (folder/(original[0]+suffix)).write_bytes(b"keep")
    old=snap()
    if name=="orphan":
        backup=folder/(original[1]+".rfbackup")
        backup.write_bytes(b"precious")
        execute("normal",32)
        assert backup.read_bytes()==b"precious"
    else:
        execute(mode,expected,crash,fail,again)
        if mode.startswith("plus-late-"):
            key=original[1]+(suffix if mode=="plus-late-original" else ".rfbackup")
            assert snap()=={**old,key:b"keep"}
            (folder/key).unlink()
        if mode=="plus-uncertain":
            assert (folder/"private/cia.done").is_file()
            assert not (folder/"private/cia.receipt").exists()
            for f in original:
                assert (folder/(f+".rfbackup")).read_bytes()==b"old"
            assert (folder/obsolete).read_bytes()==b"old"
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
                if mode in ("plus","plus-uncertain"):
                    expected_files.update({p+suffix:b"old" for p in original+[obsolete]})
                assert after==expected_files,after
            else: assert after==old,(name,after)
            execute("cancel")
            assert snap()==after
    cases.append(name)
    print("PASS",name)

run("first","first",committed=True)
for mode in ("plus-late-original","plus-late-backup","plus-vanished","plus-uncertain"):
    run(mode,mode,expected=31,committed=mode=="plus-uncertain")
run("plus-success","plus",committed=True)
run("plus-conflict","plus-conflict",expected=52)
run("plus-cancel","plus-cancel")
run("plus-cutoff","plus-cutoff",expected=31)
for stage in range(1,7):
    run(f"plus-stop-{stage}",f"plus-stop-{stage}",expected=31)
for stage in range(1,11):
    run(f"plus-dir-{stage}",f"plus-dir-{stage}",expected=31)
for step in range(1,14):
    # Before the commit decision the old title must be live. Afterwards every
    # previous file must still be recoverable, even halfway through archiving.
    run("plus-exit-"+str(step),"plus",crash=step,expected=61,committed=step>8)
    run("plus-fail-"+str(step),"plus",fail=step,expected=31 if step<=8 else 0,committed=step>8)
run("success",committed=True)
run("cancel","cancel")
run("cancel-at-cutoff","cutoff",expected=31)
for problem in ["open","sync","close","dir"]:
    run(problem+"-error",problem,expected=31)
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
