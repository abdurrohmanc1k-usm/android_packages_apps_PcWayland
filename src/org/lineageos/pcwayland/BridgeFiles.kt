package org.lineageos.pcwayland

import android.system.Os
import java.io.FileDescriptor

/** The files that come with a bridge line (BRIDGE.md, "File descriptors"). */
object BridgeFiles {
    /** The whole file with pread: a memfd's offset is the sender's, already at the end. Null when empty or past [maxBytes]. */
    fun read(fd: FileDescriptor, maxBytes: Long): ByteArray? = runCatching {
        val size = Os.fstat(fd).st_size
        if (size <= 0 || size > maxBytes) return null
        val bytes = ByteArray(size.toInt())
        var done = 0
        while (done < bytes.size) {
            val count = Os.pread(fd, bytes, done, bytes.size - done, done.toLong())
            if (count <= 0) return null
            done += count
        }
        bytes
    }.getOrNull()
}
