# llm-sessions

[English](README.md)

Lista las sesiones de los clientes de LLM de terminal que encuentra (Claude Code, Codex, Gemini CLI, Antigravity `agy`, opencode, Copilot CLI), agrupadas por directorio en una lista plegable, y permite retomarlas, ocultarlas, borrarlas o empezar otras nuevas.

![La lista: sesiones por directorio, con su fecha, mensajes, tamaño, herramienta y título](docs/screenshot.es.svg)

Un cliente solo aparece si su programa (`claude`, `codex`, `gemini`, `agy`, `opencode`, `copilot`) está en tu `PATH`, porque es el que retoma sus sesiones. Si falta alguno (por ejemplo `copilot` instalado con `npm --prefix ~/.local`), añade su carpeta al `PATH`.

Compilar e instalar (en `~/.local` por defecto; `PREFIX=/usr` para instalarlo en el sistema):

    make && make install

Necesita ncursesw, sqlite3, jansson y gettext. En macOS: `brew install ncurses sqlite jansson gettext pkgconf` y el mismo `make`.

Para compilar solo algunos clientes: `make TOOLS="claude codex gemini" install`. Sin `agy`, `opencode` ni `copilot` no hace falta sqlite3. En el ebuild de Gentoo cada uno es un USE (`tool-claude`…), todos activados.

Las releases traen también binarios listos: estáticos para Linux (x86_64 y ARM, aarch64) y otro para macOS (Apple silicon) que necesita esos mismos paquetes de Homebrew; se compila y arranca en GitHub, pero aún no se ha probado en un Mac con sesiones de verdad.

Windows: no funciona de forma nativa; usa el binario de Linux dentro de WSL (ve las sesiones de los clientes instalados en WSL). Para instalar WSL: `wsl --install -d <distro>`, con cualquiera de las de `wsl --list --online`. Si no instala el sistema, asegúrate de que las instrucciones de virtualización (Intel VT-x, AMD-V o SVM) estén activas en la BIOS.

Teclas:

- `↑` `↓` o `j` `k`, `RePág` `AvPág`, `Inicio` `Fin`: moverse.
- `→` o `Enter`: abrir un directorio; `←`: cerrarlo.
- `Enter` sobre una sesión: retomarla en su directorio. Si parece que ya está abierta, pregunta antes; con Claude Code en Linux ofrece cerrar la otra y traerla aquí (se pierde lo que hubiera escrito sin enviar).
- `n`: sesión nueva en el directorio bajo el cursor.
- `N`: lo mismo, escribiendo antes el directorio.
- `F2` o `e`: renombrar una sesión. El nombre lo guarda `llm-sessions` (`~/.local/share/llm-sessions/names.json`), así que el propio cliente no lo muestra; déjalo vacío para volver al original.
- `i`: información de una sesión (nombres, id, actividad, estado, primer y último mensaje) o de un directorio (sesiones por cliente, abiertas, tamaño, fechas).
- `d`: borrar u ocultar una sesión, o todas las de un directorio; `Esc` cancela. Ocultar solo la quita de esta lista: no se borra nada, y con `d` entre las ocultas se vuelve a mostrar. El cursor empieza en Ocultar, salvo con Codex, `agy` y opencode, que borran con su propia orden: ahí empieza en Borrar, así que `d` y `Enter` borra. `Espacio` marca la casilla para empezar desde entonces en lo que elijas, en esa herramienta. Para borrar hace falta Codex 0.140.0 o `agy` 1.5.19, o posterior. Con Claude Code en Linux, las abiertas se cierran antes.
- `x`: cerrar una sesión abierta en otra ventana (Claude Code en Linux).
- `/`: filtrar; `Esc`: quitar el filtro.
- `t`, `T`: cambiar la herramienta que se muestra, hacia delante o hacia atrás, entre las que tienen sesiones; la última, y por tanto la primera con `T`, son las sesiones ocultas, si hay.
- `s`: ordenar por actividad o A–Z.
- `a`: editar los argumentos para la herramienta.
- `r`: recargar. También recarga sola cuando la ventana recupera el foco, y durante un minuto tras abrir una sesión.
- `?` o `F1`: todas las teclas y la versión.
- `q`: salir.

Las sesiones se abren en una ventana nueva y la lista se queda: una ventana de tmux o screen si estás dentro de uno, y si no un terminal gráfico (el que estés usando, si lo conoce: Konsole, kitty, Alacritty, WezTerm, Ghostty, Ptyxis, GNOME Terminal, xterm). En los demás casos (consola pura, SSH o macOS, fuera de tmux y screen) la herramienta sustituye a la lista en el mismo terminal.

`LLM_SESSIONS_TERMINAL` define la orden que abre la ventana (`LLM_SESSIONS_TERMINAL="st -e"`); definida pero vacía, usa siempre el mismo terminal.

Una sesión nueva abre un formulario con:

- **Directorio:** `Tab` lo completa, y se crea si hace falta.
- **Cliente:** los que tengas instalados, con su número.
- **Mensaje:** el primero del chat, que se envía al abrirlo; vacío, solo lo abre.
- **Argumentos:** solo para esa sesión.
- **Abrir en:** una ventana, este terminal, o tmux o screen en este terminal.

Teclas del formulario:

- `↑` `↓` o `Tab`: moverse entre los campos.
- `←` `→`: cambiar el cliente o dónde abrirla.
- `Enter`: editar el directorio, los argumentos o el mensaje; en los demás campos, abrir la sesión.
- `1`, `2`…: abrirla directamente con ese cliente.
- `Esc`: cancelar.
- Mientras editas un texto, `Enter` termina y `Esc` deshace; en el mensaje y los argumentos, `Tab` también termina y pasa al campo siguiente.

Opciones:

- `-l`, `--list`: saca todas las sesiones menos las ocultas, separadas por tabuladores: herramienta, id, directorio, mensajes, tamaño, fecha y título.
- `-l json`, `--list=json`: lo mismo como array JSON, con el primer y el último mensaje, y si está oculta.
- `-l hide`, `--list=hide`: solo las ocultas.
- `-l claude`, `--list=claude`: solo las sesiones de esa herramienta. Todo esto se puede combinar, en cualquier orden: `-l hide,claude,agy,json`.
- `-d`, `--delete ID|DIR...`: borra sesiones por su id, por cómo empieza, o las de un directorio (`.`, `~` o con una `/`; no las de los de dentro); si hay varias, primero las lista. Enseña cada una y pregunta; con `--yes` no pregunta, y necesita el id completo, nunca un directorio. Al preguntar también se puede ocultar. Saca los ids borrados; sale con 1 si alguna no se borró.
- `--hide ID|DIR...`, `--show ID|DIR...`: quitan sesiones de la lista, o las vuelven a mostrar, indicadas de la misma forma. No preguntan; no se borra nada. Sacan los ids que cambian.
- `-h`, `--help`: ayuda.
- `-V`, `--version`: versión y licencia.

Cualquier otro argumento se pasa a la herramienta al retomar o empezar una sesión; detrás de `--`, también los que coinciden con los nuestros, como `--help` o `-l` (`llm-sessions -- --help`) (se ven en la cabecera; `a` los edita, con comillas como en la shell).

Ver [docs/design.md](docs/design.md), [docs/adding-a-tool.md](docs/adding-a-tool.md) y [docs/test-coverage.md](docs/test-coverage.md) (en inglés).
