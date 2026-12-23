from pydantic import BaseModel, ConfigDict, Field


class AccessFlatPatchIn(BaseModel):
    """What an access manager may change on a flat. Its number and building are refused, not ignored."""
    model_config = ConfigDict(extra="forbid")

    name: str | None = Field(default=None, max_length=200)
    access_enabled: bool | None = None


class AccessTagPatchIn(BaseModel):
    model_config = ConfigDict(extra="forbid")

    enabled: bool
