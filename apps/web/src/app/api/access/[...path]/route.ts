import { accessRelay, type Allowed } from "@/lib/accessRelay";

// Key management (roles `access` and `dev`, checked by the backend).
const ALLOWED: Allowed = [
  ["GET", /^(flats|scans)$/],
  ["GET", /^flats\/\d+$/],
  ["PATCH", /^(flats|tags)\/\d+$/],
  ["POST", /^flats\/\d+\/pin\/generate$/],
  ["POST", /^scans\/\d+\/assign$/],
];

const relay = accessRelay("/v2/access", ALLOWED);

export { relay as GET, relay as POST, relay as PATCH };
