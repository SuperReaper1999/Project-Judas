export default {
  "version": 1,
  "name": "Return a favour",
  "interval": 0.1,
  "switchAdvantage": 0,
  "actions": [
    {
      "id": "assist",
      "weight": 1,
      "considerations": [
        {
          "fact": "trust",
          "min": 0,
          "max": 1,
          "curve": "linear"
        }
      ]
    },
    {
      "id": "wait",
      "weight": 0.25,
      "considerations": [
        {
          "fact": "available",
          "min": 0,
          "max": 1,
          "curve": "linear"
        }
      ]
    }
  ]
};
