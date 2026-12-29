package org.lineageos.pcwayland.core

/** What an Android file installs: a distro package, a Flatpak reference or an AppImage. */
enum class PackageKind { DEB, RPM, FLATPAKREF, APPIMAGE }

/** The package a file holds, as the container reads it: [manager] installs it ("apt", "dnf", "zypper", "flatpak", "appimage"). */
data class InstallTarget(val manager: String, val name: String, val version: String)

/**
 * Installing a package file from Android in a container (README, "Installing packages"). Scripts run in the
 * container with a pty (like [LinuxPackages]) and print one marked line the app reads back; the container's
 * package manager that fits its distro is the one found there.
 */
object LinuxInstall {
    private const val MARKER = "PCINST"
    private const val EXIT_MARKER = "PCEXIT"
    private const val NO_MANAGER = "none"
    private const val ROOT = "root"
    const val APPIMAGE_MANAGER = "appimage"

    private val KIND_BY_TYPE = mapOf(
        "application/vnd.debian.binary-package" to PackageKind.DEB,
        "application/x-debian-package" to PackageKind.DEB,
        "application/x-rpm" to PackageKind.RPM,
        "application/x-redhat-package-manager" to PackageKind.RPM,
        "application/vnd.flatpak.ref" to PackageKind.FLATPAKREF,
        "application/vnd.appimage" to PackageKind.APPIMAGE,
        "application/x-iso9660-appimage" to PackageKind.APPIMAGE,
    )

    private val KIND_BY_EXTENSION = mapOf(
        "deb" to PackageKind.DEB,
        "rpm" to PackageKind.RPM,
        "flatpakref" to PackageKind.FLATPAKREF,
        "appimage" to PackageKind.APPIMAGE,
    )

    /** The kind of a file by its MIME type, else by its name's extension; null for anything else. */
    fun kindOf(mime: String?, name: String): PackageKind? =
        KIND_BY_TYPE[mime?.lowercase()] ?: KIND_BY_EXTENSION[name.substringAfterLast('.', "").lowercase()]

    // $1: the file. One line: PCINST <tab> manager <tab> name <tab> version (manager "none": this distro cannot install it).
    private val DEB_SCRIPT = listOf(
        "if command -v apt-get >/dev/null 2>&1 && command -v dpkg-deb >/dev/null 2>&1 && n=\$(dpkg-deb -f \"\$1\" Package 2>/dev/null) && [ -n \"\$n\" ]; then",
        "  printf '$MARKER\\t%s\\t%s\\t%s\\n' apt \"\$n\" \"\$(dpkg-deb -f \"\$1\" Version 2>/dev/null)\"",
        "else printf '$MARKER\\t$NO_MANAGER\\t\\t\\n'; fi",
    ).joinToString("\n")

    private val RPM_SCRIPT = listOf(
        "m=none; command -v zypper >/dev/null 2>&1 && m=zypper; command -v dnf >/dev/null 2>&1 && m=dnf",
        "if [ \"\$m\" != none ] && command -v rpm >/dev/null 2>&1 && n=\$(rpm -qp --qf '%{NAME}' \"\$1\" 2>/dev/null) && [ -n \"\$n\" ]; then",
        "  printf '$MARKER\\t%s\\t%s\\t%s\\n' \"\$m\" \"\$n\" \"\$(rpm -qp --qf '%{VERSION}-%{RELEASE}' \"\$1\" 2>/dev/null)\"",
        "else printf '$MARKER\\t$NO_MANAGER\\t\\t\\n'; fi",
    ).joinToString("\n")

    // A .flatpakref is an INI file: Name= is the application id, Title= its name for people.
    private val FLATPAKREF_SCRIPT = listOf(
        "n=\$(sed -n 's/^Name=//p' \"\$1\" | head -n1 | tr -d '\\r'); t=\$(sed -n 's/^Title=//p' \"\$1\" | head -n1 | tr -d '\\r')",
        "if command -v flatpak >/dev/null 2>&1 && [ -n \"\$n\" ]; then",
        "  printf '$MARKER\\t%s\\t%s\\t%s\\n' flatpak \"\${t:-\$n}\" \"\$n\"",
        "else printf '$MARKER\\t$NO_MANAGER\\t\\t\\n'; fi",
    ).joinToString("\n")

    private val INSPECT_SCRIPTS = mapOf(
        PackageKind.DEB to DEB_SCRIPT,
        PackageKind.RPM to RPM_SCRIPT,
        PackageKind.FLATPAKREF to FLATPAKREF_SCRIPT,
    )

    /** The command that prints the file's package (one [MARKER] line); null for an AppImage, which has no manager. */
    fun inspectArgv(kind: PackageKind, path: String): List<String>? =
        INSPECT_SCRIPTS[kind]?.let { listOf("sh", "-c", it, "sh", path) }

    /** The package of [kind] in the output of [inspectArgv] (a pty's: lines may end in \r), or null when none can install it. */
    fun parseInspect(output: String): InstallTarget? {
        val line = output.lineSequence().map { it.trimEnd('\r') }.firstOrNull { it.startsWith("$MARKER\t") } ?: return null
        val parts = line.split('\t')
        val manager = parts.getOrNull(1).orEmpty()
        val name = parts.getOrNull(2).orEmpty()
        if (manager == NO_MANAGER || manager.isEmpty() || name.isEmpty()) return null
        return InstallTarget(manager, name, parts.getOrNull(3).orEmpty())
    }

    /** An AppImage has no package to read: its file name, without the extension, is what the person sees. */
    fun appImageTargetOf(fileName: String): InstallTarget =
        InstallTarget(APPIMAGE_MANAGER, fileName.replace(CONTROLS, "").substringBeforeLast('.', fileName).ifEmpty { fileName }, "")

    private val CONTROLS = Regex("[\\u0000-\\u001F]")

    private val INSTALLERS: Map<String, (String) -> List<String>> = mapOf(
        "apt" to { path -> listOf("apt-get", "install", "-y", path) },
        "dnf" to { path -> listOf("dnf", "install", "-y", path) },
        "zypper" to { path -> listOf("zypper", "--non-interactive", "--no-gpg-checks", "install", path) },
        "flatpak" to { path -> listOf("flatpak", "install", "-y", "--noninteractive", "--system", path) },
    )

    /** How to install the file at [path] with [manager]: root for the distro's packages and the system Flatpak. Null for an unknown manager. */
    fun installCommand(manager: String, path: String, fileName: String): RemoveCommand? {
        if (manager == APPIMAGE_MANAGER) return RemoveCommand(appImageArgv(path, fileName), null)
        return INSTALLERS[manager]?.invoke(path)?.let { RemoveCommand(it, ROOT) }
    }

    /** Environment for installing: no question from apt's configuration dialogs. */
    val INSTALL_ENVIRONMENT = mapOf("DEBIAN_FRONTEND" to "noninteractive")

    // $1: the file, $2: its safe name, $3: the name to show. Copies it to ~/Applications, makes it executable and
    // writes the desktop entry the container's app list reads.
    private val APPIMAGE_SCRIPT = listOf(
        "set -e",
        "d=\"\$HOME/Applications\"; mkdir -p \"\$d\" \"\$HOME/.local/share/applications\"",
        "cp -f \"\$1\" \"\$d/\$2\"; chmod +x \"\$d/\$2\"",
        "printf '[Desktop Entry]\\nType=Application\\nName=%s\\nExec=\"%s\" %%U\\nTerminal=false\\nCategories=Utility;\\nX-AppImage=true\\n' \"\$3\" \"\$d/\$2\" > \"\$HOME/.local/share/applications/appimage-\$2.desktop\"",
    ).joinToString("\n")

    private fun appImageArgv(path: String, fileName: String): List<String> {
        val safe = safeNameOf(fileName)
        return listOf("sh", "-c", APPIMAGE_SCRIPT, "sh", path, safe, appImageTargetOf(fileName).name)
    }

    /** A file name for ~/Applications: letters, digits, dot, dash and underscore only (the desktop entry's Exec needs no quoting). */
    fun safeNameOf(fileName: String): String =
        fileName.substringAfterLast('/').replace(Regex("[^A-Za-z0-9._-]"), "_").trimStart('.').ifEmpty { "app.AppImage" }.take(120)

    /** [command] followed by one [EXIT_MARKER] line with its exit status: a pty gives none of its own. */
    fun withExitStatus(command: List<String>): List<String> =
        listOf("sh", "-c", "\"\$@\"; printf '\\n$EXIT_MARKER\\t%s\\n' \$?", "sh") + command

    /** The exit status [withExitStatus] printed, or null when the output has none (the command could not run). */
    fun exitStatusOf(output: String): Int? =
        output.lineSequence().map { it.trimEnd('\r') }.lastOrNull { it.startsWith("$EXIT_MARKER\t") }
            ?.substringAfter('\t')?.toIntOrNull()
}
