# Open Second Brain integration: Hermes + Moji AI

This guide describes the supported integration boundary for the Moji firmware
repository. It does **not** add Open Second Brain code to the ESP32 firmware.

## 1. Target architecture

- **Hermes:** install the Open Second Brain native Hermes plugin and activate its
  memory provider. The provider starts its own local `o2b mcp` stdio bridge.
- **Moji AI:** connect the MCP Hub to the Open Second Brain Streamable HTTP
  endpoint. The Moji AI backend obtains the `brain_*` tools through the Hub.
- **Shared memory:** both installations join the same Open Second Brain store
  through the store's supported file-sync mechanism.
- **Home Assistant:** keep the existing HA WebSocket channel for realtime
  events and commands. Open Second Brain MCP is a separate request/response
  memory channel; it does not replace HA WebSocket.

The Hermes provider is intentionally **not** routed through the MCP Hub. The
official Hermes integration is a native memory provider that launches a local
stdio bridge with `--harness hermes`; it handles prompt context, recall,
turn capture and memory synchronization. The Moji backend uses the Hub's
remote MCP connection. Both reach the same shared partition of the Brain Store.

## 2. Repository boundary

`moji-stock-plus` is currently a Docker firmware builder and source overlay.
Its patch registers device-side XiaoZhi MCP tools such as
`self.display.set_page`, `self.display.set_weather` and
`self.display.set_emotion`. These are tools implemented by the ESP32 device;
they do not make the firmware an MCP client and they are not the place to
configure an external Brain server.

The external Open Second Brain connection belongs in the **AI backend / MCP
Hub**, not in `patch/apply_moji_smart_display.py` or the ESP-IDF build image.
No firmware change is required for this integration.

## 3. Create the shared store

Use a server-side store that holds only the `shared/` partition. This allows
Moji AI to use durable shared memories without giving the Moji MCP endpoint
access to Hermes' private partition.

The commands below assume a fresh store and a server account dedicated to
Open Second Brain. Install Bun `>=1.1.0` and pin the same tested package
version on both machines:

```bash
bun add -g open-second-brain@2.6.4
o2b version
```

On the server that runs the MCP endpoint:

```bash
mkdir -p /srv/open-second-brain/store
mkdir -p ~/.config/open-second-brain
```

Create `~/.config/open-second-brain/config.yaml`:

```yaml
store_root: /srv/open-second-brain/store
agent_name: moji-mcp-hub-agent
timezone: Asia/Ho_Chi_Minh
```

Initialize the shared-only store **once**:

```bash
o2b store init --partitions shared
o2b init --agent-name moji-mcp-hub-agent --timezone Asia/Ho_Chi_Minh
o2b store path
o2b doctor
```

Keep this server's `/srv/open-second-brain/store/shared/` partition in the
file-sync set. Do not sync its machine config or device-local state directory.

## 4. Expose a restricted MCP endpoint for the Hub

The current Open Second Brain MCP server supports Streamable HTTP, bearer/API
key authentication, and an allowlist of tools. Expose only the memory tools
Moji needs; do not expose the full administration and maintenance surface.

Set a strong API key in the service environment (not in source control):

```bash
export OPEN_SECOND_BRAIN_MCP_API_KEY='<generate-a-long-random-secret>'
```

Start the server:

```bash
o2b mcp \
  --transport http \
  --host 0.0.0.0 \
  --port 8765 \
  --tool-profile full \
  --allow-tool brain_feedback \
  --allow-tool brain_apply_evidence \
  --allow-tool brain_note \
  --allow-tool brain_pinned_context \
  --allow-tool brain_query \
  --allow-tool brain_search \
  --allow-tool brain_recall_gate \
  --allow-tool brain_context \
  --allow-tool brain_context_pack \
  --allow-tool brain_context_pack_outcome \
  --allow-tool brain_pre_compact_extract \
  --allow-tool brain_board
```

The endpoint URL is `http://<server-address>:8765`. The server also exposes
`GET /health`; verify locally with:

```bash
curl -fsS http://127.0.0.1:8765/health
```

Security requirements:

- When binding to a non-loopback address, keep
  `OPEN_SECOND_BRAIN_MCP_API_KEY` set. The server refuses an unauthenticated
  non-loopback bind.
- Permit port 8765 only from the MCP Hub host or the private WireGuard/LAN
  network. Do not expose it directly to the public Internet.
- Use TLS when the connection crosses an untrusted network; otherwise keep it
  on a private Docker network or WireGuard interface.
- Store the API key in the Hub's secret store / environment, never in Git.
- Do not enable broad Brain administration or dream tools for Moji unless a
  concrete use case requires them.

## 5. Connect the MCP Hub

Configure the Hub to add one remote MCP server:

- Name: `open-second-brain`
- Transport: **Streamable HTTP**
- URL: `http://<server-address>:8765`
- Header: `Authorization: Bearer <OPEN_SECOND_BRAIN_MCP_API_KEY>`

This is the connection contract, not a claim about a particular Hub's config
file schema. The Hub implementation must support MCP Streamable HTTP and
forward the server's `tools/list` schemas and `tools/call` requests. If the
Hub supports only stdio or legacy SSE, it needs an adapter or a local stdio
connection instead.

In the Moji AI backend, enable these Hub tools in the model's tool registry.
Keep the upstream names and JSON input schemas intact, or namespace them
consistently (for example, `brain.search` mapped to `brain_search`). The
ESP32 firmware should not call the Brain HTTP endpoint directly.

Recommended Moji AI behavior:

1. Before answering a question that depends on a durable user preference or
   past decision, call `brain_context` or `brain_context_pack`.
2. Use `brain_search` / `brain_query` for targeted recall.
3. Save only durable preferences, explicit corrections and decisions using
   `brain_feedback` or `brain_note`; do not turn every transient utterance
   into a memory.
4. Never store passwords, access tokens, API keys or other secrets.
5. Treat recalled memories as context, not as authorization to perform
   security-sensitive Home Assistant actions. HA automations and permissions
   remain authoritative.

## 6. Join Hermes to the same shared partition

The Open Second Brain store is append-only and designed to be synchronized
between devices. Each device needs its own machine config, `device_id` and
device-local state. Never copy Hermes' machine config or device-local state
from the server.

On the Hermes/Qubes machine:

1. Install Bun `>=1.1.0`.
2. Install the official Hermes plugin and publish its bundled CLI before running
   any `o2b` setup commands:

   ```bash
   hermes plugins install itechmeat/open-second-brain --enable
   ~/.hermes/plugins/open-second-brain/scripts/o2b install-cli
   ```

3. Configure a local store root, for example `~/brain-store`, in
   `~/.config/open-second-brain/config.yaml`:

   ```yaml
   vault: ~/ObsidianVault
   store_root: ~/brain-store
   agent_name: hermes-qubes-agent
   timezone: Asia/Ho_Chi_Minh
   ```

   The Hermes memory provider requires a configured vault. Use your existing
   Obsidian-compatible vault, or create an empty one with
   `mkdir -p ~/ObsidianVault`; the Brain Store can still live separately at
   `~/brain-store`.

4. Sync **only** the server's `shared/` partition into
   `~/brain-store/shared/`. Wait until `shared/store.json` and its data have
   arrived. Do not sync the server's machine config or device-local state.
5. On this trusted Hermes machine, add the private partition locally and bind
   this device to the existing store:

   ```bash
   o2b store init --partitions shared,private
   o2b init --vault ~/ObsidianVault --agent-name hermes-qubes-agent --timezone Asia/Ho_Chi_Minh
   o2b store path
   o2b doctor
   ```

6. Activate the memory provider and restart the gateway:

   ```bash
   hermes memory setup open-second-brain
   hermes gateway restart
   ```

7. Verify:

   ```bash
   hermes memory status
   cd ~/.hermes/plugins/open-second-brain && o2b doctor --vault ~/ObsidianVault --repo .
   ```

The official provider uses a local stdio bridge and advertises a curated
12-tool memory surface. The first command should show the provider as
available; gateway logs should show that the provider registered its tools.

If Open Second Brain is already initialized on Hermes, do not run
`o2b store init` blindly. First inspect `o2b store path` and
`o2b store device list`; join the existing store rather than creating a
second store ID.

## 7. Store synchronization and privacy

- Use Syncthing or another file-sync tool that carries the selected partition.
  Open Second Brain does not perform file synchronization itself.
- Sync `shared/` to the server and Hermes.
- Keep `private/` only on machines trusted with private records. The server
  should report that it does not hold the private partition.
- Never sync the device-local state directory or machine config.
- The store uses append-only records and per-device files; do not place the
  device-local state directory on a shared mount.
- Obsidian Sync skips hidden folders. If using it alone, configure an explicit
  store root and sync the partition folders through a tool that includes them.

## 8. Acceptance checks

The integration is complete only when all checks pass:

1. Server: `o2b store path` shows the expected store ID and only the shared
   partition; `o2b doctor` has no failure.
2. Endpoint: `GET /health` succeeds and the MCP Hub completes
   `initialize`, `tools/list` and a harmless `tools/call`.
3. Hub: only the allowlisted Brain memory tools are exposed to Moji AI.
4. Hermes: `hermes memory status` shows
   `Provider: open-second-brain` and `available`.
5. Cross-agent: write a non-sensitive test memory from one side and verify
   that it becomes searchable from the other after file sync completes.
6. HA: realtime HA events continue over the separate HA WebSocket channel;
   Brain MCP calls are not used as an event-push transport.

## 9. Important limitation before backend wiring

This repository does not currently contain the MCP Hub or the Moji AI
backend/orchestrator. It contains the ESP32 firmware build tooling and
firmware-side MCP tool registrations only. Therefore this guide establishes
the server, store-sharing and Hermes integration contract. The final Hub
configuration and the Moji backend tool-registry change must be made in the
actual MCP Hub/backend repository.

References:

- [Open Second Brain Hermes install](https://github.com/itechmeat/open-second-brain/blob/main/install/hermes.md)
- [Open Second Brain MCP server](https://github.com/itechmeat/open-second-brain/blob/main/docs/mcp.md)
- [Open Second Brain brain store and sync](https://github.com/itechmeat/open-second-brain/blob/main/docs/brain-store.md)
- [Moji firmware repository](https://github.com/lehoangminh0707/moji-stock-plus)
