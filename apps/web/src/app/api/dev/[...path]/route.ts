import { NextRequest, NextResponse } from "next/server";

// Server-side relay from the developer console to the access backend's /v2/dev API. The
// browser never talks to the backend directly, so the backend needs no CORS and its
// address stays private. Authorization is the staff member's own Supabase token: the
// backend verifies it and checks the `dev` role itself; this route only makes sure
// nothing but /v2/dev endpoints can be reached through it (never /device/* or /admin/*).
const ALLOWED: [method: string, path: RegExp][] = [
  ["GET", /^(overview|devices|firmware|buildings|scans|flats|audit)$/],
  ["GET", /^flats\/\d+$/],
  ["POST", /^(flats|buildings|devices|firmware|sync\/refresh)$/],
  ["PATCH", /^(flats|tags|buildings)\/\d+$/],
  ["PATCH", /^devices\/[A-Za-z0-9_-]{1,64}$/],
  ["DELETE", /^(flats|tags|scans)\/\d+$/],
  ["PUT", /^flats\/\d+\/pin$/],
  ["POST", /^flats\/\d+\/(pin\/generate|tags)$/],
  ["POST", /^firmware\/\d+\/activate$/],
  ["POST", /^scans\/\d+\/assign$/],
];

async function relay(request: NextRequest, { params }: RouteContext<"/api/dev/[...path]">) {
  const { path } = await params;
  const endpoint = path.join("/");
  if (!ALLOWED.some(([method, re]) => method === request.method && re.test(endpoint))) {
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
    const res = await fetch(`${base.replace(/\/$/, "")}/v2/dev/${endpoint}${request.nextUrl.search}`, {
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
}

export { relay as GET, relay as POST, relay as PATCH, relay as PUT, relay as DELETE };
