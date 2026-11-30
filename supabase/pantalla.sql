-- Estado actual del tacho: una sola fila (id = 1) que el ESP32 va pisando.
-- La web la lee seguido para mostrar lo mismo que la pantalla del tacho.
create table public.pantalla (
  id smallint primary key check (id = 1),
  actualizado_en timestamptz not null default now(),
  modo text not null check (modo in ('normal', 'tapa_abierta', 'vaciado', 'sin_medicion')),
  distancia_cm real,
  nivel_pct smallint check (nivel_pct between 0 and 100),
  estado text
);

-- cada vez que el ESP32 actualiza la fila, se guarda la hora
create function public.pantalla_hora() returns trigger
language plpgsql set search_path = '' as $$
begin
  new.actualizado_en := now();
  return new;
end;
$$;

create trigger pantalla_hora before update on public.pantalla
for each row execute function public.pantalla_hora();

-- Seguridad: con la clave pública se puede leer, crear y actualizar esta fila, no borrarla.
alter table public.pantalla enable row level security;

create policy "web lee la pantalla" on public.pantalla for select to anon using (true);
create policy "esp32 crea la pantalla" on public.pantalla for insert to anon with check (id = 1);
create policy "esp32 actualiza la pantalla" on public.pantalla for update to anon using (id = 1) with check (id = 1);

grant select, insert, update on public.pantalla to anon;
