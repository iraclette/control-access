import datetime as dt
import hmac

from fastapi import FastAPI, Header, HTTPException, Request

from app.core.config import settings
from app.api.routes.device import router as device_router
from app.api.routes.enroll import router as enroll_router
from app.api.routes import admin_router, buildings_router, devices_router, firmware_router, tags_router, scans_router, dev_router, dev_admin_router, access_router

app = FastAPI(title="Building Access API (v1)")
app.include_router(device_router)
app.include_router(enroll_router)
app.include_router(admin_router)
app.include_router(buildings_router)
app.include_router(devices_router)
app.include_router(firmware_router)
app.include_router(tags_router)
app.include_router(scans_router)
app.include_router(dev_router)
app.include_router(dev_admin_router)
app.include_router(access_router)


@app.get("/health")
def health():
    return {"ok": True, "ts": dt.datetime.utcnow().isoformat()}


# Controllers post their log lines here (BOOT LOOP, SYNC PARSE FAILED, ...).
@app.post("/device_logs")
async def device_log(
    request: Request,
    x_device_secret: str = Header(None)
):
    if not x_device_secret or not hmac.compare_digest(x_device_secret, settings.DEVICE_SECRET):
        raise HTTPException(status_code=403, detail="Forbidden")

    body = await request.json()
    msg = body.get("msg", "")

    print(f"[ESP LOG] {msg}", flush=True)

    return {"ok": True}
