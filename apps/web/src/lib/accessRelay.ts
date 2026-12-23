import { NextRequest, NextResponse } from "next/server";

// Server-side relay from the staff console to the access backend. The browser never talks to
// the backend directly, so the backend needs no CORS and its address stays private.
// Authorization is the staff member's own Supabase token: the backend verifies it and checks
// their role itself; the relay only makes sure nothing but the listed endpoints can be
// reached through it (never /device/* or /admin/*).
export type Allowed = [method: string, path: RegExp][];

export function accessRelay(prefix: "/v2/dev" | "/v2/access", allowed: Allowed) {
  return async function relay(request: NextRequest, { params }: { params: Promise<{ path: string[] }> }) {
    const { path } = await params;
    const endpoint = path.join("/");
    if (!allowed.some(([method, re]) => method === request.method && re.test(endpoint))) {
      return NextResponse.json({ detail: "not found" }, { status: 404 });
    }

    const base = process.env.ACCESS_API_URL;
    if (!base) return NextResponse.json({ detail: "ACCESS_API_URL is not set" }, { status: 503 });

    const authorization = request.headers.get("authorization");
    if (!authorization) return NextResponse.json({ detail: "missing token" }, { status: 401 });

    const headers: Record<string, string> = { Authorization: authorization };
    const contentType = request.headers.get("content-type");
    if (contentType) headers["content-type"] = contentType; // JSON, or multipart for firmware uploads
    const hasBody = request.method !== "GET" && request.method !== "DELETE";

    try {
      const res = await fetch(`${base.replace(/\/$/, "")}${prefix}/${endpoint}${request.nextUrl.search}`, {
        method: request.method,
        headers,
        body: hasBody ? await request.arrayBuffer() : undefined,
        cache: "no-store",
        signal: AbortSignal.timeout(60_000),
      });
      return new NextResponse(res.status === 204 ? null : res.body, {
        status: res.status,
        headers: { "content-type": res.headers.get("content-type") ?? "application/json", "cache-control": "no-store" },
      });
    } catch {
      return NextResponse.json({ detail: "access backend unreachable" }, { status: 502 });
    }
  };
}
