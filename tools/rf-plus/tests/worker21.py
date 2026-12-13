"""Extract worker policy into a JVM fixture. Android scheduling and installation are simulated."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[3]
src = root / 'src/android/app/src/main/java/org/citra/citra_emu/utils'
worker = (src / 'CiaInstallWorker.kt').read_text(encoding='utf8')
body = worker[worker.index('    private fun halt'):worker.index('    private external fun installCIA')]
body = body.replace('override fun doWork', 'fun doWork').replace('android.util.Log.w', 'printlnForTest')
docs = (src / 'CiaDocuments.kt').read_text(encoding='utf8')
gates = docs[docs.index('    fun exclusive('):docs.index('    fun journal(')] + \
    docs[docs.index('    @Synchronized\n    fun enterCommit'):docs.index('    fun prefs(')]
test = r'''
@file:Suppress("UNUSED_PARAMETER")
import java.io.File
import java.nio.file.Files
import java.util.concurrent.locks.ReentrantReadWriteLock
enum class Result { OK, FAIL, RETRY;
    companion object {
        fun failure()=FAIL
        fun success()=OK
        fun retry()=RETRY
    }
}
object R { object string { val cia_install_notification_installing=1 } }
class CiaItem(val uri:String,val name:String,val info:String="",val problem:String="",
              val kind:Int=3,val installed:Int = -1,val group:String="")
object Uri { fun parse(s:String)=this; val lastPathSegment="" }
class Context {
    val values=mutableMapOf<String,String>()
    val dir=Files.createTempDirectory("worker21").resolve("journal").toString()
    fun ciaText(zh:String,en:String)=en
    fun getString(resource:Int,vararg data:Any)="label"
    fun getString(key:String, fallback:String?)=values[key]?:fallback
    fun getBoolean(key:String, fallback:Boolean)=values[key]?.toBoolean()?:fallback
    fun putString(key:String,value:String)=apply { values[key]=value }
    fun putBoolean(key:String,value:Boolean)=putString(key,value.toString())
    fun edit()=this
    fun remove(key:String)=apply{values.remove(key)}
    fun apply(){}
    fun commit()=true
}
object CiaQueue {
    val directoryLock=ReentrantReadWriteLock()
    fun journal(c:Context)=c.dir
    var items=List(3){CiaItem("uri","item$it")}
    fun read(c:Context,k:String)=items
    fun save(c:Context,k:String,items:List<CiaItem>){}
    fun remember(c:Context,k:String){}
    fun prefs(c:Context)=c
''' + gates + r'''
}
class Worker {
    val context=Context()
    val prefs=context
    val key="test"
    var index=0
    var runAttemptCount=0
    var checkpoint=""
    var committing=false
    val isStopped=false
    val cancelled get()=prefs.getBoolean("$key/cancel",false)
    val notification=this
    val manager=this
    val inputData=this
    var directory=context.dir
    var foreground=true
    var started=false
    var calls=mutableListOf<Int>()
    var outcome="ok"
    var stopDuring=false
    fun getString(k:String):String?=directory
    fun getStringArray(k:String):Array<String>?=null
    fun getForegroundInfo()=this
    fun setForegroundAsync(x:Worker)=this
    fun get(){check(foreground); started=true}
    fun setOngoing(b:Boolean)=this
    fun setAutoCancel(b:Boolean)=this
    fun setProgress(a:Int,b:Int,c:Boolean)=this
    fun setContentText(s:String)=this
    fun build()=this
    fun notify(n:Int,m:Worker){}
    fun cancel(n:Int){}
    fun update(s:String){}
    fun printlnForTest(vararg items:Any){}
    fun install(item:CiaItem):String {
        check(started)
        calls.add(index)
        if(stopDuring) CiaQueue.stop(context,key)
        return outcome
    }
''' + body + r'''
}
fun main(){
    for(i in 0..2) Worker().apply {
        foreground=false
        runAttemptCount=i
        check(doWork()==if(i<2) Result.RETRY else Result.FAIL)
        check(calls.isEmpty())
    }
    Worker().apply {
        CiaQueue.stop(context,key)
        check(!CiaQueue.enterCommit(context,key))
        check(doWork()==Result.OK && calls.isEmpty())
    }
    Worker().apply {
        check(CiaQueue.enterCommit(context,key))
        CiaQueue.stop(context,key)
        check(prefs.getBoolean("$key/committing",false))
        check(!CiaQueue.enterCommit(context,key))
    }
    Worker().apply {
        stopDuring=true
        check(doWork()==Result.OK && calls==listOf(0))
    }
    Worker().apply {
        outcome="playing"
        check(doWork()==Result.RETRY && calls==listOf(0))
        outcome="ok"
        check(doWork()==Result.OK && calls==listOf(0,0,1,2))
    }
    Worker().apply {
        prefs.putString("$key/0","ok")
        File(context.dir+".receipt").writeText("$key:1")
        check(doWork()==Result.OK && calls==listOf(2))
        check(prefs.getString("$key/1",null)=="ok")
    }
    Worker().apply {
        directory="changed"
        check(doWork()==Result.FAIL && calls.isEmpty())
    }
    for(error in listOf("recovery","conflict","journal")) Worker().apply {
        outcome=error
        check(doWork()==Result.FAIL && calls==listOf(0))
    }
    Worker().apply {
        File(context.dir+".receipt").writeText("$key:1")
        CiaQueue.stop(context,key)
        check(doWork()==Result.OK && calls.isEmpty())
        check(prefs.getString("$key/1",null)=="ok")
        check(prefs.getString("libraryRevision",null)=="$key/1" && !started)
    }
    Worker().apply {
        CiaQueue.items=listOf(CiaItem("u","base",kind=0,group="g"),
            CiaItem("u","update",kind=1,group="g"),CiaItem("u","dlc",kind=2,group="g"),
            CiaItem("u","other",kind=2,group="h"))
        outcome="invalid"
        check(doWork()==Result.FAIL && calls==listOf(0,3))
        check(prefs.getString("$key/2",null)=="base_failed")
    }
    println("PASS stop after commit receipt, skip related updates and DLC only")
    val read=CiaQueue.directoryLock.readLock()
    read.lock()
    try {
        val t=Thread { check(!CiaQueue.exclusive { error("uninstall during batch") }) }
        val failed=java.util.concurrent.atomic.AtomicBoolean()
        t.setUncaughtExceptionHandler { _,_ -> failed.set(true) }
        t.start()
        t.join()
        check(!failed.get())
    } finally { read.unlock() }
    check(CiaQueue.exclusive { CiaQueue.exclusive { true } })
    check(!CiaQueue.directoryLock.isWriteLocked)
    println("PASS no destructive action during batch, reentrant migration and lock release")
    check(CiaQueue.directoryLock.readLockCount==0)
    println("PASS simulated foreground attempts, stop cutoff, game pause, receipt deduplication, directory changes, recovery and conflicts")
}
'''
Path(sys.argv[1]).write_text(test, encoding='utf8')
