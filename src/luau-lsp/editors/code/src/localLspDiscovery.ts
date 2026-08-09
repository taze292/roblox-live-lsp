import { fetch } from "undici";

export const EXECUTOR_PORT_RANGE = 11;

export interface OtherCursorLspInstance {
  relayUrl: string;
  connectUrl: string;
  connected: boolean;
  username?: string;
  userId?: number;
}

export const discoverOtherCursorLspInstances = async (
  configuredPort: number,
  currentPort?: number,
): Promise<OtherCursorLspInstance[]> => {
  const discovered = await Promise.all(
    Array.from({ length: EXECUTOR_PORT_RANGE }, async (_, offset) => {
      const port = configuredPort + offset;
      if (port === currentPort) {
        return undefined;
      }

      const relayUrl = `http://127.0.0.1:${port}`;
      try {
        const response = await fetch(`${relayUrl}/relay/info`, {
          signal: AbortSignal.timeout(250),
        });
        if (!response.ok) {
          return undefined;
        }
        const info = (await response.json()) as {
          connected?: unknown;
          username?: unknown;
          userId?: unknown;
          upstreamUrl?: unknown;
        };
        const upstreamUrl =
          typeof info.upstreamUrl === "string" ? info.upstreamUrl : undefined;
        if (info.connected !== true && !upstreamUrl) {
          return undefined;
        }

        let connectUrl = relayUrl;
        if (upstreamUrl) {
          const parsed = new URL(upstreamUrl);
          if (parsed.protocol !== "http:" && parsed.protocol !== "https:") {
            return undefined;
          }
          connectUrl = upstreamUrl.replace(/\/+$/, "");
        }

        return {
          relayUrl,
          connectUrl,
          connected: info.connected === true,
          username:
            typeof info.username === "string" ? info.username : undefined,
          userId: typeof info.userId === "number" ? info.userId : undefined,
        };
      } catch {
        return undefined;
      }
    }),
  );

  const unique = new Map<string, OtherCursorLspInstance>();
  for (const instance of discovered) {
    if (instance && !unique.has(instance.connectUrl)) {
      unique.set(instance.connectUrl, instance);
    }
  }
  return Array.from(unique.values());
};
