-- A third staff role: `access`, for the person who hands out keys (residents, PINs, cards)
-- through the access backend's /v2/access API. It gets nothing in this schema: is_staff()
-- backs every "staff write"/"staff read" policy, including storage and leads, so it now
-- names the roles that edit the website instead of accepting any row in site.staff.
alter table site.staff drop constraint staff_role_check;
alter table site.staff add constraint staff_role_check check (role in ('dev', 'staff', 'access'));

create or replace function site.is_staff() returns boolean
language sql stable security definer set search_path = '' as $$
  select exists (select 1 from site.staff where user_id = (select auth.uid()) and role in ('dev', 'staff'));
$$;
