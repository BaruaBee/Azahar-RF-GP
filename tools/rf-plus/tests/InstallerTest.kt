package org.citra.citra_emu.utils

fun main() {
    check(CiaPlan.accepts("game.CIA") && CiaPlan.accepts("patch.ZcIa"))
    check(!CiaPlan.accepts("not.cia.zip") && !CiaPlan.accepts("cia"))
    var dirs = 0
    CiaPlan.walk(0, { it.toString() }, {}) { i, add ->
        dirs++
        if (i < 20000) add(i + 1)
        add(0)
    }
    check(dirs == 20001)
    var passes = 0
    try {
        CiaPlan.walk(0, { it.toString() }, {
            if (++passes > 7) throw InterruptedException()
        }) { i, add -> add(i + 1) }
        error("Cancellation ignored")
    } catch (_: InterruptedException) { check(passes == 8) }
    fun item(category: String, v: Int, old: Int = -1, bytes: Long = 4294967296L) =
        CiaItem("uri", "file.cia", "0004" + category + "00123400|$v|$bytes|$old|Game")
    val game = item("0000", 0)
    val update = item("000E", 8, 6)
    val smaller = item("000E", 8, 6, 999)
    val older = item("000E", 4, 6)
    val dlc = item("008C", 1)
    val installed = item("0001", 5, 5)
    val broken = CiaItem("bad", "bad.cia", "", "invalid")
    val list = CiaPlan.prepare(listOf(dlc, older, installed, smaller, update, broken, game))
    check(CiaPlan.sequence(list) == listOf(game, update, dlc))
    check(game.group == update.group && update.group == dlc.group)
    check(CiaPlan.sequence(list).sumOf { it.bytes } == 12884901888L)
    check(older.note == "downgrade" && installed.note == "installed")
    check(update.note == "upgrade" && smaller.note == "duplicate" && !broken.selected)
    CiaPlan.select(list, older, true)
    check(older.selected && !update.selected)
    CiaPlan.select(list, broken, true)
    check(!broken.selected)
    fun pack(h:String) = CiaItem("doc/$h","$h.cia",
        "0004008C00123400|3|1200|2|sha256:" + h.repeat(64) + "|Game DLC")
    val alternatives = CiaPlan.prepare(listOf(pack("a"), pack("b")))
    check(alternatives.all { !it.selected && it.note=="alternatives" && it.name=="Game DLC" })
    CiaPlan.select(alternatives, alternatives.last(), true)
    check(CiaPlan.sequence(alternatives).single() == alternatives.last())
    check(CiaPlan.sequence(CiaPlan.prepare(listOf(pack("a"), pack("a")))).size == 1)
    println("PASS ambiguous DLC, explicit selection and identical manifests")
    println("PASS 20001 directories, cycles, cancel, extensions, grouping, 12 GiB, ordering, versions and conflicts")
}
