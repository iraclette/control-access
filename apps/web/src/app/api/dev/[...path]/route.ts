import { accessRelay, type Allowed } from "@/lib/accessRelay";

// The developer console's endpoints (role `dev`, checked by the backend).
const ALLOWED: Allowed = [
  ["GET", /^(overview|devices|firmware|buildings|scans|flats|audit)$/],
  ["GET", /^flats\/\d+$/],
  ["POST", /^(flats|buildings|devices|firmware|sync\/refresh)$/],
  ["PATCH", /^(flats|tags|buildings)\/\d+$/],
  ["PATCH", /^devices\/[A-Za-z0-9_-]{1,64}$/],
  ["PUT", /^devices\/[A-Za-z0-9_-]{1,64}\/enroller-pin$/],
  ["DELETE", /^(flats|tags|scans)\/\d+$/],
  ["PUT", /^flats\/\d+\/pin$/],
  ["POST", /^flats\/\d+\/(pin\/generate|tags)$/],
  ["POST", /^firmware\/\d+\/activate$/],
  ["POST", /^scans\/\d+\/assign$/],
];

const relay = accessRelay("/v2/dev", ALLOWED);

export { relay as GET, relay as POST, relay as PATCH, relay as PUT, relay as DELETE };
