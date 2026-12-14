// Licensed under GPLv3 or any later version
package org.citra.citra_emu.utils

// One owner for the emulator. Retained by the Activity ViewModel across rotation.
// Only the main thread changes ownership or delivers UI events. Workers may read it.
internal class EmulationSession private constructor(val id: Long) {
    private var dispatched = false
    private var pendingExit = 0
    private var readyPending = false
    private var readyDelivered = false
    var ended = false
        private set

    val active get() = current === this

    fun claimWorker(): Boolean {
        if (!active || ended || dispatched) return false
        dispatched = true
        return true
    }

    fun stop(): Boolean {
        if (!active) return false
        current = null
        return true
    }

    fun takeReady(): Boolean {
        if (!active || !readyPending) return false
        readyPending = false
        readyDelivered = true
        return true
    }

    fun queueExit(result: Int) {
        if (active && !ended && result != 0) {
            ended = true
            readyPending = false
            pendingExit = result
        }
    }

    fun takeExit(): Int {
        if (!active) return 0
        return pendingExit.also { pendingExit = 0 }
    }

    companion object {
        @Volatile
        private var current: EmulationSession? = null

        fun begin(id: Long): EmulationSession = EmulationSession(id).also { current = it }

        fun accepts(id: Long) = current?.id == id

        // Completion may arrive between two Activity instances during a configuration change.
        fun markReady(id: Long): EmulationSession? {
            val owner = current ?: return null
            if (owner.id != id || owner.ended || owner.readyDelivered) return null
            owner.readyPending = true
            return owner
        }
    }
}
