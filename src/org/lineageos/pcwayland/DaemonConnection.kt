package org.lineageos.pcwayland

import android.net.LocalSocket
import android.net.LocalSocketAddress
import org.lineageos.pcwayland.core.DaemonClient
import org.lineageos.pcwayland.core.DaemonTransport
import java.io.BufferedReader
import java.io.Closeable
import java.io.FileDescriptor
import java.io.IOException
import java.io.InputStreamReader

/** pc-containerd's socket (/dev/socket/pc-containerd) as a [DaemonTransport]. */
class LocalSocketTransport(private val socket: LocalSocket) : DaemonTransport<FileDescriptor>, Closeable {
    private val reader = BufferedReader(InputStreamReader(socket.inputStream, Charsets.UTF_8))
    private var pendingFds: Array<FileDescriptor>? = null

    override fun send(line: String, fd: FileDescriptor?) {
        socket.setFileDescriptorsForSend(fd?.let { arrayOf(it) })
        socket.outputStream.write(line.toByteArray(Charsets.UTF_8))
        socket.outputStream.flush()
    }

    override fun readLine(): String? {
        val line = reader.readLine()
        pendingFds = socket.ancillaryFileDescriptors
        return line
    }

    override fun takeFd(): FileDescriptor? = pendingFds?.firstOrNull().also { pendingFds = null }

    // SO_RCVTIMEO: a read past it fails with an IOException (EAGAIN) from LocalSocketImpl.
    override fun setReadTimeout(ms: Int) {
        socket.soTimeout = ms
    }

    override fun close() = socket.close()
}

object DaemonConnection {
    private const val SOCKET = "pc-containerd"

    /** Runs [use] with a fresh connection; null when the daemon cannot be reached. */
    fun <T> withClient(use: (DaemonClient<FileDescriptor>) -> T): T? {
        val socket = LocalSocket()
        return try {
            socket.connect(LocalSocketAddress(SOCKET, LocalSocketAddress.Namespace.RESERVED))
            LocalSocketTransport(socket).use { use(DaemonClient(it)) }
        } catch (e: IOException) {
            null
        } finally {
            runCatching { socket.close() }
        }
    }

    /**
     * A connection the caller keeps and closes (a long request such as `watch_apps`, which another thread ends by
     * closing it); null when the daemon cannot be reached.
     */
    fun open(): LocalSocket? {
        val socket = LocalSocket()
        return try {
            socket.connect(LocalSocketAddress(SOCKET, LocalSocketAddress.Namespace.RESERVED))
            socket
        } catch (e: IOException) {
            runCatching { socket.close() }
            null
        }
    }
}
